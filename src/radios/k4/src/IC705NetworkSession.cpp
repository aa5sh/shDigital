// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include "shdigi/radios/icom/IC705CivTelemetry.hpp"
#include "shdigi/radios/icom/IcomNetworkPacketCodec.hpp"
#include "shdigi/radios/icom/IcomTxReadback.hpp"
#include "shdigi/radios/icom/IcomTxAudioStream.hpp"
#include "IC705TxAudioPacer.hpp"

#include <QDateTime>
#include <algorithm>
#include <cmath>
#include <QElapsedTimer>
#include <QHostInfo>
#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cerrno>
#include <system_error>
#include <array>
#include <utility>
#include <map>

namespace shdigi::icom {
namespace {
using Codec = NetworkPacketCodec;
void le16(Bytes& p, std::size_t at, std::uint16_t v) {
  qToLittleEndian(v, p.data() + at);
}
void le32(Bytes& p, std::size_t at, std::uint32_t v) {
  qToLittleEndian(v, p.data() + at);
}
void be16(Bytes& p, std::size_t at, std::uint16_t v) {
  qToBigEndian(v, p.data() + at);
}

class IC705NetworkSession final : public RadioEventSource,
                                  public IRadioControl,
                                  public IRadioAudioSink,
                                  public IC705TxPreflightSource,
                                  public IC705WaveformTransport,
                                  public IRadioCwKeyer {
 public:
  IC705NetworkSession(IC705DatagramWriter writer, bool enableTransmit,
                      IC705AudioDatagramSender audioSender)
      : writer_(std::move(writer)), audioSender_(std::move(audioSender)),
        transmitEnabled_(enableTransmit) {
    if (!audioSender_) audioSender_ = sendIC705AudioDatagram;
    if (!writer_) writer_ = [](QUdpSocket& socket, std::span<const std::uint8_t> bytes,
                              const QHostAddress& address, std::uint16_t port) {
      return socket.writeDatagram(reinterpret_cast<const char*>(bytes.data()),
                                  bytes.size(), address, port);
    };
    for (auto& channel : channels_) {
      auto* c = &channel;
      QObject::connect(&c->socket, &QUdpSocket::readyRead, this,
                       [this, c] { read(*c); });
    }
    timer_.setInterval(100);
    QObject::connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
    txTimer_.setInterval(5);
    txTimer_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&txTimer_, &QTimer::timeout, this, [this] { updateTransmit(); });
  }
  ~IC705NetworkSession() override { disconnect(); }
  RadioConnectionState connectionState() const noexcept override { return state_; }
  TxSessionObservation transmitObservation(const TxSafetySnapshot& requirements) const override {
    auto actual = requirements;
    actual.connected = state_ == RadioConnectionState::ready;
    auto observation = txReadback_.observation(actual, elapsed_.isValid() ? elapsed_.nsecsElapsed() : -1);
    observation.maximumAlcFraction = maximumAlcFraction_;
    return observation;
  }
  bool receiveRestored() const override {
    return state_ == RadioConnectionState::ready && rxRestored_ &&
        !txGuard_.shutdownUnconfirmed() &&
        (txGuard_.state() == TxSessionState::complete || txGuard_.state() == TxSessionState::fault);
  }
  TxSessionState transmitState() const override { return txGuard_.state(); }
  std::string transmitError() const override {
    auto detail = txGuard_.error();
    if (!txAudioError_.empty()) detail += ": " + txAudioError_;
    return detail;
  }
  bool waveformTransmitAvailable() const override {
    return transmitEnabled_ && duplexNegotiated_ && state_ == RadioConnectionState::ready;
  }
  void refreshTransmitClockHealth(bool healthy) override {
    txRequirements_.clockHealthy = healthy;
    clockHealthAt_ = elapsed_.isValid() ? elapsed_.nsecsElapsed() : -1;
  }
  bool startTransmitWaveform(std::span<const float> samples, std::uint32_t sampleRate,
      double gain, const TxSafetySnapshot& requirements, std::int64_t audioStartEpoch,
      bool allowPartialStart) override {
    if (!transmitEnabled_ || state_ != RadioConnectionState::ready ||
        !channels_[1].ready || !channels_[2].ready || !duplexNegotiated_ ||
        pendingFrequency_ || pendingMode_ || pendingDataMode_) return false;
    if (txBusy()) { haltTransmitWaveform(); return false; }
    const auto now = elapsed_.nsecsElapsed();
    const auto epochNow = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    const auto permittedLateness = allowPartialStart
        ? static_cast<qint64>(samples.size()) * 1'000'000'000LL / 12000 : 100'000'000LL;
    if (audioStartEpoch < 0 ||
        (allowPartialStart && audioStartEpoch && epochNow - audioStartEpoch >= permittedLateness) ||
        (audioStartEpoch &&
        (audioStartEpoch < epochNow - permittedLateness || audioStartEpoch > epochNow + 1'000'000'000)))
      return false;
    if (samples.size() > static_cast<std::size_t>(
            maximumTransmitNanoseconds(requirements.route.mode) / 1'000'000'000LL * 12'000))
      return false;
    TxAudioStream validation;
    if (!validation.start(samples, sampleRate, gain, 0,
                          channels_[2].localId, channels_[2].remoteId)) return false;
    if (!txGuard_.start(transmitObservation(requirements), (samples.size() + 239) / 240, now))
      return false;
    // Never replay a previous tuning setter during this transmission.
    channels_[1].history.clear();
    auto& history = channels_[0].history;
    for (auto it = history.begin(); it != history.end();) {
      if (it->second.size() == Codec::streamRequestPacketSize) it = history.erase(it);
      else ++it;
    }
    txWaveform_.assign(samples.begin(), samples.end());
    txGain_ = gain;
    txRequirements_ = requirements;
    clockHealthAt_ = now;
    txAudioStart_ = audioStartEpoch ? now + audioStartEpoch - epochNow : 0;
    txAllowPartialStart_ = allowPartialStart;
    txAudioScheduled_ = audioStartEpoch != 0;
    rxRestored_ = false;
    txErrorReported_ = false;
    txAudioStarted_ = false;
    txAudioError_.clear();
    txAudioDrainUntil_ = 0;
    txAudio_.prepare();
    txTimer_.start();
    updateTransmit();
    return true;
  }
  bool setTransmitAlcLimit(double fraction) override {
    if (txBusy() || !std::isfinite(fraction) || fraction < 0.1 || fraction > 0.25) return false;
    maximumAlcFraction_ = fraction;
    return true;
  }
  bool setTransmitAudioGain(double gain) override {
    if (!txBusy() || !std::isfinite(gain) || gain < 0 || gain > 1) return false;
    txGain_ = gain;
    return !txAudioStarted_ || txAudio_.setGain(gain);
  }
  void haltTransmitWaveform() override {
    if (!elapsed_.isValid() || !txBusy()) return;
    releaseTxAudio(); txWaveform_.clear();
    txGuard_.halt(elapsed_.nsecsElapsed());
    updateTransmit();
  }
  void setNetworkUsername(std::string_view username) override {
    username_ = std::string(username);
  }
  void connectNetwork(std::string_view host, std::uint16_t port,
                      std::string_view password) override {
    disconnect();
    if (host.empty() || !port || username_.empty() || password.empty() ||
        username_.size() > 16 || password.size() > 16 ||
        Codec::obfuscateCredential(username_).size() != username_.size() ||
        Codec::obfuscateCredential(password).size() != password.size()) {
      fail("IC-705 requires a host, UDP control port, and ASCII username/password of 1–16 characters.");
      return;
    }
    password_ = std::string(password);
    channels_[0].port = port;
    tokenRequest_ = static_cast<std::uint16_t>(QRandomGenerator::global()->generate());
    setState(RadioConnectionState::connecting);
    elapsed_.start(); lastControl_ = lastAudio_ = receiveResumeAt_ = 0; ticks_ = 0;
    address_.clear();
    timer_.start();
    const auto attempt = generation_;
    QHostInfo::lookupHost(QString::fromUtf8(host.data(), host.size()), this,
      [this, attempt](const QHostInfo& info) {
        if (attempt != generation_) return;
        for (const auto& address : info.addresses()) {
          if (address.protocol() == QAbstractSocket::IPv4Protocol) {
            address_ = address;
            for (auto& c : channels_) {
              if (!c.socket.bind(QHostAddress::AnyIPv4, 0)) {
                fail("IC-705 could not bind local UDP ports."); return;
              }
              c.localId = 0x53480000U | c.socket.localPort();
            }
            control(channels_[0], 3);
            return;
          }
        }
        fail("IC-705 host lookup failed: no IPv4 address found.");
      });
  }
  void disconnect() override {
    closing_ = true;
    txTimer_.stop(); releaseTxAudio(); txWaveform_.clear();
    if (elapsed_.isValid()) txGuard_.transportFailure(elapsed_.nsecsElapsed());
    // Best effort before sockets close; failure must not recurse through fail().
    if (txKeyMayBeActive_ && channels_[1].ready) sendPtt(false);
    txKeyMayBeActive_ = false;
    // Stop scope data output so CI-V is quiet for the next controller.
    if (channels_[1].ready && scopeRequestedAt_ >= 0)
      query(CivCodec::buildFrame(civAddress_, 0x27, Bytes{0x11, 0x00}), false);
    scope_.reset(); scopeRequestedAt_ = -1; scopeSeenAt_ = 0;
    startupSequence_.reset(); duplexNegotiated_ = rxRestored_ = false;
    radioIdentity_.clear(); radioName_.clear();
    ++generation_;
    if (token_ && channels_[0].remoteId) sendToken(1);
    for (auto& c : channels_) {
      if (c.remoteId) control(c, 5);
      c.socket.close(); c.port = 0; c.remoteId = 0;
      c.sequence = 1; c.inner = 0; c.ready = false; c.receiveSeen = false;
      c.history.clear(); c.startupError.clear(); c.lastDataSentAt = 0;
    }
    timer_.stop(); password_.clear();
    pendingMode_ = pendingDataMode_ = false; receivedMode_.reset(); receivedDataMode_ = false; token_ = 0; authSequence_ = 0;
    requested_ = authenticated_ = audioSeen_ = false;
    observedTransmitting_.reset(); txObservedAt_ = 0;
    txReadback_.reset();
    civReadbackSeen_ = false;
    civCodec_.reset(); pendingCapabilities_.clear(); pendingFrequency_.reset();
    setState(RadioConnectionState::disconnected);
    closing_ = false;
  }
  bool setSecondaryReceiverEnabled(bool enabled) override { return !enabled; }
  bool sendGuardedControl(std::string_view command) override {
    if (state_ != RadioConnectionState::ready || !channels_[1].ready) return false;
    Bytes frame(command.begin(), command.end());
    if (frame.size() < 6 || frame[0] != 0xfe || frame[1] != 0xfe ||
        frame[2] != ic705Address || frame[3] != controllerAddress || frame.back() != 0xfd)
      return false;
    const bool frequencyQuery = frame.size() == 6 && frame[4] == 0x03;
    const bool frequencySet = frame.size() == 11 && frame[4] == 0x05;
    const bool modeQuery = frame.size() == 6 && frame[4] == 0x04;
    const bool dataQuery = frame == CivCodec::dataModeQuery(ic705Address);
    const bool modeSet = frame == CivCodec::buildFrame(ic705Address, 0x06, Bytes{1, 1});
    const bool dataSet = frame == CivCodec::buildFrame(ic705Address, 0x1a, Bytes{6, 1, 1});
    if (!frequencyQuery && !frequencySet && !modeQuery && !dataQuery && !modeSet && !dataSet)
      return false;
    if ((frequencySet || modeSet || dataSet) && txBusy()) return false;
    if ((frequencySet || modeSet || dataSet) &&
        (!observedTransmitting_ || *observedTransmitting_ ||
         elapsed_.elapsed() - txObservedAt_ > 2500)) return false;
    if (modeSet) pendingMode_ = true;
    if (dataSet) pendingDataMode_ = true;
    if (modeSet || dataSet) tuneDeadline_ = elapsed_.elapsed() + 3000;
    if (frequencySet) {
      const auto hz = CivCodec::decodeFrequency(std::span(frame).subspan(5, 5));
      if (!hz || *hz < 100'000 || *hz > 500'000'000) return false;
      pendingFrequency_ = hz;
      tuneDeadline_ = elapsed_.elapsed() + 3000;
    }
    frame[2] = civAddress_;
    return query(frame);
  }
  // Icom CI-V CW keying (Icom IC-705 CI-V Reference Guide, revision 4b):
  // 0x17 sends up to 30 characters ("^" joins characters with no gap, used
  // for prosigns), 0x17 0xFF stops; 0x14 0x0C sets the keying speed (0000-0255
  // BCD for 6-48 WPM); mode 0x06 03 is CW. In CW mode the radio transmits the
  // text only with break-in (semi or full) on, or with PTT held. Key commands are never cached, so
  // a late UDP retransmit cannot send the text again.
  CwKeyerDialect cwDialect() const noexcept override { return CwKeyerDialect::icomCiv; }
  bool cwKeyerReady() const override {
    return transmitEnabled_ && state_ == RadioConnectionState::ready && channels_[1].ready && !txBusy();
  }
  bool sendCwText(std::string_view encoded) override {
    if (!cwKeyerReady() || !cwTextAllowed(CwKeyerDialect::icomCiv, encoded)) return false;
    return query(CivCodec::buildFrame(civAddress_, 0x17, Bytes(encoded.begin(), encoded.end())), false);
  }
  bool stopCw() override {
    if (state_ != RadioConnectionState::ready || !channels_[1].ready) return false;
    return query(CivCodec::buildFrame(civAddress_, 0x17, Bytes{0xff}), false);
  }
  bool setCwSpeed(int wpm) override {
    if (!cwKeyerReady()) return false;
    const auto limits = cwKeyerLimits(CwKeyerDialect::icomCiv);
    const int clamped = std::clamp(wpm, limits.minWpm, limits.maxWpm);
    const int level = static_cast<int>(std::lround((clamped - 6) * 255.0 / 42.0));
    const auto bcd = [](int value) { return static_cast<std::uint8_t>(((value / 10) << 4) | (value % 10)); };
    return query(CivCodec::buildFrame(civAddress_, 0x14,
                                      Bytes{0x0c, bcd(level / 100), bcd(level % 100)}), false);
  }
  bool selectCwMode() override {
    if (!cwKeyerReady()) return false;
    return query(CivCodec::buildFrame(civAddress_, 0x06, Bytes{0x03, 0x01})) &&
        query(CivCodec::modeQuery(civAddress_));
  }
  bool prepareTransmitEnvironment(TransmitEnvironment) override { return false; }
  bool beginTransmitAudio(TransmitEnvironment) override { return false; }
  bool sendTransmitAudio(TransmitEnvironment, std::span<const std::uint8_t>) override { return false; }
  void endTransmitAudio() override { haltTransmitWaveform(); }

 private:
  struct Channel {
    QUdpSocket socket;
    QString startupError;
    std::uint16_t port{}, sequence{1}, inner{};
    std::uint32_t localId{}, remoteId{};
    bool ready{}, receiveSeen{};
    qint64 lastDataSentAt{};
    std::uint16_t receivedSequence{};
    std::map<std::uint16_t, Bytes> history;
  };
  void setState(RadioConnectionState state) {
    if (state_ == state) return;
    state_ = state; emit connectionStateChanged(state);
  }
  void fail(const QString& message) {
    if (closing_) return;
    disconnect(); setState(RadioConnectionState::error); emit failure(message);
  }
  Bytes header(Channel& c, std::size_t size, std::uint16_t type = 0) {
    auto p = Codec::controlPacket(type, 0, c.localId, c.remoteId);
    p.resize(size); le32(p, 0, static_cast<std::uint32_t>(size)); return p;
  }
  bool write(Channel& c, const Bytes& p) {
    if (!closing_ && (state_ == RadioConnectionState::disconnected ||
                      state_ == RadioConnectionState::error)) return false;
    errno = 0;
    const auto sent = writer_(c.socket, p, address_, c.port);
    const auto nativeError = errno;
    if (sent != static_cast<qint64>(p.size())) {
      const auto channel = &c == &channels_[0] ? "control" : &c == &channels_[1] ? "CI-V" : "audio";
      auto detail = QStringLiteral("IC-705 %1 UDP send to %2:%3 failed: %4 (Qt socket error %5)")
          .arg(channel).arg(address_.toString()).arg(c.port).arg(c.socket.errorString())
          .arg(static_cast<int>(c.socket.error()));
      if (nativeError)
        detail += QStringLiteral("; OS error %1: %2").arg(nativeError)
            .arg(QString::fromStdString(std::system_category().message(nativeError)));
      if (sent >= 0)
        detail += QStringLiteral("; short datagram write (%1 of %2 bytes)").arg(sent).arg(p.size());
      const auto type = Codec::littleEndian16(p, 4);
      if (!closing_ && !c.ready && !audioSeen_ && p.size() == 16 &&
          (type == 3 || type == 6)) {
        // Initial network access may become available after the first send.
        // Keep the socket and retry the handshake on the regular 500 ms tick.
        c.startupError = detail;
        return false;
      }
      fail(detail);
      return false;
    }
    const auto type = Codec::littleEndian16(p, 4);
    // Idle packets are only for an otherwise quiet channel. In particular,
    // continuous audio itself keeps the audio session alive, as in wfview's
    // sendTrackedPacket idle-timer reset. Pings keep their separate schedule.
    if (type == 0 && elapsed_.isValid()) c.lastDataSentAt = elapsed_.elapsed();
    if (p.size() == 16 && (type == 3 || type == 6)) c.startupError.clear();
    return true;
  }
  bool tracked(Channel& c, Bytes p) {
    le16(p, 6, c.sequence);
    c.history[c.sequence++] = p;
    c.history.erase(static_cast<std::uint16_t>(c.sequence - 257));
    return write(c, p);
  }
  void control(Channel& c, std::uint16_t type, std::uint16_t seq = 0) {
    write(c, Codec::controlPacket(type, seq, c.localId, c.remoteId));
  }
  void sendToken(std::uint8_t kind) {
    auto& c = channels_[0]; auto p = header(c, 64);
    qToBigEndian<std::uint32_t>(48, p.data() + 16);
    p[20] = 1; p[21] = kind; be16(p, 22, authSequence_++);
    le16(p, 26, tokenRequest_); le32(p, 28, token_);
    be16(p, 36, 0x0798); tracked(c, std::move(p));
  }
  bool query(const Bytes& bytes, bool remember = true) {
    auto& c = channels_[1]; auto p = header(c, 21 + bytes.size());
    p[16] = 0xc1; le16(p, 17, static_cast<std::uint16_t>(bytes.size()));
    be16(p, 19, c.inner++);
    std::copy(bytes.begin(), bytes.end(), p.begin() + 21);
    if (remember) return tracked(c, std::move(p));
    le16(p, 6, c.sequence++);
    return write(c, p);
  }
  bool publishToneSetting(const CivFrame& frame) {
    RadioTelemetryUpdate update;
    if (!decodeIC705ToneSetting(frame, update)) return false;
    if (update.cwPitchHz || update.rttyMarkHz || update.rttyShiftHz) emit telemetryUpdated(update);
    return true;
  }
  bool txBusy() const {
    const auto s = txGuard_.state();
    return s == TxSessionState::negotiating || s == TxSessionState::confirmingRoute ||
        s == TxSessionState::keying || s == TxSessionState::streaming || s == TxSessionState::stopping;
  }
  TxSessionObservation currentTxObservation() const {
    auto requirements = txRequirements_;
    const auto now = elapsed_.nsecsElapsed();
    requirements.clockHealthy = requirements.clockHealthy && clockHealthAt_ >= 0 &&
        now >= clockHealthAt_ && now - clockHealthAt_ <= TxSessionGuard::freshnessLimit;
    return transmitObservation(requirements);
  }
  bool queryTxRoute() {
    return query(CivCodec::frequencyQuery(civAddress_)) &&
        query(CivCodec::modeQuery(civAddress_)) && query(CivCodec::dataModeQuery(civAddress_)) &&
        query(CivCodec::splitQuery(civAddress_)) && query(CivCodec::configuredPowerQuery(civAddress_)) &&
        query(CivCodec::dataInputQuery(civAddress_)) &&
        query(CivCodec::meterQuery(civAddress_, 0x11)) &&
        query(CivCodec::meterQuery(civAddress_, 0x12)) &&
        query(CivCodec::meterQuery(civAddress_, 0x13)) &&
        query(CivCodec::transmitStateQuery(civAddress_));
  }
  bool sendPtt(bool transmit) {
    // Key commands are never cached: a late UDP retransmit must not re-key.
    return query(CivCodec::buildFrame(civAddress_, 0x1c, Bytes{0, static_cast<std::uint8_t>(transmit)}), false);
  }
  // Stops the audio thread's sending and takes back the audio channel.
  void releaseTxAudio() {
    txAudio_.cancel();
    if (!txAudioOwnsChannel_) return;
    txAudioOwnsChannel_ = false;
    channels_[2].sequence = txAudio_.status().nextSequence;
    channels_[2].lastDataSentAt = elapsed_.elapsed();
  }
  void failTxAudioSend(const IC705TxAudioPacer::Status& audio) {
    auto detail = QStringLiteral("IC-705 audio UDP send to %1:%2 failed")
        .arg(address_.toString()).arg(channels_[2].port);
    if (audio.sendResult.nativeError)
      detail += QStringLiteral("; OS error %1: %2").arg(audio.sendResult.nativeError)
          .arg(QString::fromStdString(std::system_category().message(audio.sendResult.nativeError)));
    if (audio.sendResult.sent >= 0)
      detail += QStringLiteral("; short datagram write (%1 of %2 bytes)")
          .arg(audio.sendResult.sent).arg(audio.sendSize);
    fail(detail);
  }
  void updateTransmit() {
    if (closing_ || state_ != RadioConnectionState::ready) return;
    const auto now = elapsed_.nsecsElapsed();
    if (const auto action = txGuard_.poll(currentTxObservation(), now)) {
      switch (*action) {
        case TxSessionAction::negotiate:
          // Stream capabilities are negotiated once at login, as with Icom's
          // persistent audio session. A second stream request can be rejected.
          txGuard_.negotiationReply(txGuard_.attempt(), duplexNegotiated_);
          break;
        case TxSessionAction::queryRoute:
          if (!queryTxRoute()) return;
          break;
        case TxSessionAction::key:
          txKeyMayBeActive_ = true;
          if (!sendPtt(true) || !queryTxRoute()) return;
          break;
        case TxSessionAction::forceReceive:
          releaseTxAudio(); txWaveform_.clear();
          if (!sendPtt(false) || !queryTxRoute()) return;
          break;
      }
    }
    const auto txState = txGuard_.state();
    if (txState == TxSessionState::streaming) {
      if (!txAudioStarted_) {
        // The first packet is due shortly from now at the earliest, to leave the
        // audio thread time to wake. Skip what should have been sent by then.
        const auto earliest = now + TxAudioStream::frameNanoseconds;
        const auto start = txAudioScheduled_ ? txAudioStart_ : earliest;
        const auto begin = std::max(start, earliest);
        const auto skipped = static_cast<std::size_t>((begin - start) * 12000 / 1'000'000'000LL);
        if ((!txAllowPartialStart_ && now - start > 100'000'000) || skipped >= txWaveform_.size() ||
            !txAudio_.start(std::span(txWaveform_).subspan(skipped), txGain_,
                            begin,
                            channels_[2].localId, channels_[2].remoteId,
                            channels_[2].sequence, elapsed_,
                            [send = audioSender_, descriptor = channels_[2].socket.socketDescriptor(),
                             address = address_, port = channels_[2].port](auto packet) {
                              IC705TxAudioPacer::SendResult result;
                              result.sent = send(descriptor, packet, address, port, result.nativeError);
                              return result;
                            })) {
          txGuard_.transportFailure(now); return;
        }
        txPacketsToApprove_ = (txWaveform_.size() - skipped + 239) / 240;
        txWaveform_.clear(); txAudioStarted_ = txAudioOwnsChannel_ = true;
      }
      auto audio = txAudio_.status();
      // The guards passed just above. Approve audio up to the look-ahead, so a
      // brief stall here does not stop it but a hung application does.
      if (audio.state == TxAudioState::active) {
        const auto observation = currentTxObservation();
        std::size_t approved = 0;
        while (txPacketsToApprove_ && audio.approvedAhead + approved < txApprovalLookahead) {
          if (!txGuard_.authorizeAudio(observation, now)) { releaseTxAudio(); return; }
          --txPacketsToApprove_; ++approved;
        }
        if (approved) txAudio_.approve(approved);
      }
      if (audio.sendFailed) { failTxAudioSend(audio); return; }
      if (audio.state == TxAudioState::fault) {
        txAudioError_ = audio.error;
        releaseTxAudio();
        txGuard_.transportFailure(now);
      } else if (audio.state == TxAudioState::complete) {
        releaseTxAudio();
        // The last UDP packet has left the app, but the radio may still have
        // buffered audio. Keep all guards live while it drains. HALT/faults
        // continue to force RX immediately rather than waiting here.
        if (!txAudioDrainUntil_)
          txAudioDrainUntil_ = now + Codec::transmitBufferMilliseconds * 1'000'000LL;
        if (now >= txAudioDrainUntil_) txGuard_.finish(now);
      }
    } else if (txState == TxSessionState::stopping) {
      releaseTxAudio(); txWaveform_.clear();
    } else if (txState == TxSessionState::complete || txState == TxSessionState::fault) {
      releaseTxAudio(); txWaveform_.clear();
      if (txGuard_.shutdownUnconfirmed()) {
        fail("IC-705 RX shutdown was not confirmed; transmit session closed."); return;
      }
      txKeyMayBeActive_ = false;
      if (!rxRestored_) {
        receiveResumeAt_ = elapsed_.elapsed();
        rxRestored_ = true;
      }
      if (!txErrorReported_ && !txGuard_.error().empty()) {
        txErrorReported_ = true;
        emit failure(QString::fromStdString(txGuard_.error()));
      }
      txTimer_.stop();
    }
  }
  void openCiv() {
    auto& c = channels_[1]; auto p = header(c, 22);
    p[16] = 0xc0; p[17] = 1; be16(p, 19, c.inner++); p[21] = 4;
    tracked(c, std::move(p));
  }
  void tick() {
    if (state_ == RadioConnectionState::disconnected || state_ == RadioConnectionState::error) {
      timer_.stop(); return;
    }
    const auto now = elapsed_.elapsed();
    if (!audioSeen_ && now > 10000) {
      QString detail;
      const auto& control = channels_[0];
      if (!control.startupError.isEmpty()) {
        detail = QStringLiteral("IC-705 UDP startup timed out: the computer could not send the control handshake. Last startup error: ") + control.startupError;
#ifdef Q_OS_MACOS
        detail += QStringLiteral(" Check macOS System Settings > Privacy & Security > Local Network for shDigital or shdigi_app, and the route to the radio.");
#endif
      } else if (!control.remoteId) {
        detail = QStringLiteral("IC-705 connection timed out: no UDP discovery reply from %1:%2. Check the radio address, network control port, and network access.")
            .arg(address_.toString()).arg(control.port);
      } else if (!control.ready) {
        detail = QStringLiteral("IC-705 connection timed out waiting for the radio's ready handshake.");
      } else if (!authenticated_) {
        detail = QStringLiteral("IC-705 connection timed out waiting for a network login reply.");
      } else if (!requested_) {
        detail = QStringLiteral("IC-705 connection timed out waiting for radio capabilities after login.");
      } else if (!channels_[1].port) {
        detail = QStringLiteral("IC-705 connection timed out waiting for receive-stream negotiation after login.");
      } else {
        detail = QStringLiteral("IC-705 connection timed out waiting for receive audio on the negotiated UDP stream.");
      }
      for (std::size_t i = 1; i < channels_.size(); ++i)
        if (!channels_[i].startupError.isEmpty()) detail += " Last startup error: " + channels_[i].startupError;
      fail(detail); return;
    }
    if (address_.isNull()) return;
    if (now - lastControl_ > 10000) {
      fail("IC-705 control connection timed out. Check WLAN, network control, UDP port, and credentials."); return;
    }
    if (requested_ && !txBusy() &&
        now - std::max(lastAudio_, receiveResumeAt_) > 10000) {
      fail("IC-705 receive audio timed out. Check the radio's network audio settings."); return;
    }
    if ((pendingFrequency_ || pendingMode_ || pendingDataMode_) && now > tuneDeadline_) {
      pendingFrequency_.reset(); pendingMode_ = pendingDataMode_ = false;
      emit failure(QStringLiteral("IC-705 did not confirm the requested frequency/USB-D mode change."));
    }
    ++ticks_;
    if (txBusy() && channels_[1].ready && !queryTxRoute()) return;
    for (auto& c : channels_) {
      if (&c == &channels_[2] && txAudioOwnsChannel_) continue;  // The audio thread numbers these.
      if (c.ready && now - c.lastDataSentAt >= 100 && !tracked(c, header(c, 16))) return;
    }
    if (ticks_ % 5 == 0) {
      for (auto& c : channels_) {
        if (!c.port) continue;
        if (!c.ready) { control(c, c.remoteId ? 6 : 3, c.remoteId ? 1 : 0); continue; }
        auto p = header(c, 21, 7);
        le32(p, 17, static_cast<std::uint32_t>(now)); if (!write(c, p)) return;
      }
    }
    if (channels_[1].ready && ticks_ % 5 == 0) {
      if (!query(CivCodec::transmitStateQuery(civAddress_))) return;
      if (!query(CivCodec::splitQuery(civAddress_))) return;
    }
    if (channels_[1].ready && ticks_ % 10 == 0) {
      if (!civReadbackSeen_) openCiv();
      if (!query(CivCodec::frequencyQuery(civAddress_))) return;
      if (!query(CivCodec::modeQuery(civAddress_))) return;
      if (!query(CivCodec::dataModeQuery(civAddress_))) return;
      if (!query(CivCodec::meterQuery(civAddress_, 2))) return;
      if (!query(CivCodec::configuredPowerQuery(civAddress_))) return;
      if (!query(CivCodec::dataInputQuery(civAddress_))) return;
      if (!query(CivCodec::meterQuery(civAddress_, 0x11))) return;
      if (!query(CivCodec::meterQuery(civAddress_, 0x12))) return;
      if (!query(CivCodec::meterQuery(civAddress_, 0x13))) return;
    }
    if (channels_[1].ready && ticks_ % 50 == 25 && !txBusy()) {
      // CW pitch and RTTY mark/shift: the radio's own receive tones.
      if (!query(CivCodec::buildFrame(civAddress_, 0x14, Bytes{0x09}), false)) return;
      if (!query(CivCodec::buildFrame(civAddress_, 0x1a, Bytes{0x05, 0x00, 0x50}), false)) return;
      if (!query(CivCodec::buildFrame(civAddress_, 0x1a, Bytes{0x05, 0x00, 0x51}), false)) return;
    }
    // Band scope: scope on (27 10 01) and waveform output on (27 11 01),
    // repeated while no waveform arrives.
    if (channels_[1].ready && ticks_ % 20 == 10 && !txBusy() &&
        !pendingFrequency_ && !pendingMode_ && !pendingDataMode_ &&
        now - scopeSeenAt_ > 3000 &&
        (scopeRequestedAt_ < 0 || now - scopeRequestedAt_ > 5000)) {
      scopeRequestedAt_ = now;
      if (!query(CivCodec::buildFrame(civAddress_, 0x27, Bytes{0x10, 0x01}), false)) return;
      if (!query(CivCodec::buildFrame(civAddress_, 0x27, Bytes{0x11, 0x01}), false)) return;
    }
    if (authenticated_ && ticks_ % 600 == 0) sendToken(5);
  }
  void read(Channel& c) {
    while (c.socket.hasPendingDatagrams()) {
      const auto datagram = c.socket.receiveDatagram();
      if (datagram.senderAddress() != address_ || datagram.senderPort() != c.port) continue;
      const auto raw = datagram.data();
      const auto p = std::span(reinterpret_cast<const std::uint8_t*>(raw.constData()), raw.size());
      if (p.size() < 16 || Codec::littleEndian32(p, 0) != p.size() ||
          Codec::littleEndian32(p, 12) != c.localId) continue;
      const auto type = Codec::littleEndian16(p, 4);
      if (c.remoteId && Codec::littleEndian32(p, 8) != c.remoteId) continue;
      if (&c == &channels_[0]) lastControl_ = elapsed_.elapsed();
      if (type == 1) {
        const auto resend = [this, &c](std::uint16_t seq) {
          const auto found = c.history.find(seq);
          if (found != c.history.end()) write(c, found->second);
        };
        if (p.size() == 16) resend(Codec::littleEndian16(p, 6));
        else if (p.size() <= 528 && p.size() % 2 == 0)
          for (std::size_t at = 16; at < p.size(); at += 2)
            resend(Codec::littleEndian16(p, at));
        continue;
      }
      if (type == 4 && p.size() == 16) {
        c.remoteId = Codec::littleEndian32(p, 8); control(c, 6, 1); continue;
      }
      if (type == 5) { fail("IC-705 disconnected the network session."); return; }
      if (type == 7 && p.size() == 21) {
        if (!p[16]) {
          auto reply = header(c, 21, 7); le16(reply, 6, Codec::littleEndian16(p, 6));
          reply[16] = 1; std::copy(p.begin() + 17, p.end(), reply.begin() + 17); write(c, reply);
        }
        continue;
      }
      if (type == 6 && p.size() == 16 && !c.ready) {
        c.ready = true;
        if (&c == &channels_[0]) {
          setState(RadioConnectionState::authenticating);
          tracked(c, Codec::loginPacket(username_, password_, "shDigital", 0,
                    authSequence_++, tokenRequest_, c.localId, c.remoteId));
          password_.clear();
        } else if (&c == &channels_[1]) {
          openCiv();
          if (!query(CivCodec::transmitStateQuery(civAddress_))) return;
          if (!query(CivCodec::splitQuery(civAddress_))) return;
          if (!query(CivCodec::configuredPowerQuery(civAddress_))) return;
          if (!query(CivCodec::dataInputQuery(civAddress_))) return;
        }
        continue;
      }
      if (type != 0) continue;
      // Recover bounded gaps on control/CI-V channels. Audio gaps are reported
      // as discontinuities so incomplete decoder windows are discarded.
      if (&c != &channels_[2]) {
        const auto seq = Codec::littleEndian16(p, 6);
        const auto delta = static_cast<std::uint16_t>(seq - c.receivedSequence);
        if (&c == &channels_[1] && c.receiveSeen && (delta == 0 || delta >= 0x8000)) continue;
        if (c.receiveSeen && delta > 1 && delta <= 32)
          for (std::uint16_t i = 1; i < delta; ++i)
            control(c, 1, static_cast<std::uint16_t>(c.receivedSequence + i));
        if (!c.receiveSeen || (delta > 0 && delta < 0x8000)) {
          c.receivedSequence = seq; c.receiveSeen = true;
        }
      }
      if (p.size() == 16) continue;
      if (&c == &channels_[0]) { receiveControl(p); }
      else if (&c == &channels_[1]) { receiveCiv(p); }
      else { receiveAudio(p); }
      if (state_ == RadioConnectionState::error) return;
    }
  }
  void receiveControl(std::span<const std::uint8_t> p) {
    const bool capabilities = p.size() >= 168 && (p.size() - 66) % 102 == 0;
    if (capabilities && !authenticated_) {
      pendingCapabilities_.assign(p.begin(), p.end()); return;
    }
    if (p.size() == 96 && state_ == RadioConnectionState::authenticating) {
      if (Codec::littleEndian16(p, 26) != tokenRequest_) return;
      if (Codec::littleEndian32(p, 48)) { fail("IC-705 rejected the network username/password."); return; }
      token_ = Codec::littleEndian32(p, 28); authenticated_ = true;
      sendToken(2);
      if (state_ == RadioConnectionState::error) return;
      setState(RadioConnectionState::initializing);
      if (!pendingCapabilities_.empty()) {
        auto pending = std::move(pendingCapabilities_); pendingCapabilities_.clear();
        receiveControl(pending);
      }
    } else if (capabilities && authenticated_ && !requested_) {
      for (std::size_t at = 66; at + 102 <= p.size(); at += 102) {
        const auto name = QString::fromLatin1(reinterpret_cast<const char*>(p.data() + at + 16), 32).split(QChar(0)).first();
        if (!name.contains("705")) continue;
        civAddress_ = p[at + 82];
        auto identity = Bytes(p.begin() + at, p.begin() + at + 16);
        radioIdentity_ = identity;
        radioName_ = name.toStdString();
        auto& c = channels_[0];
        startupSequence_ = authSequence_++;
        const auto encoder = transmitEnabled_ ? Codec::transmitStreamRequest : Codec::receiveStreamRequest;
        tracked(c, encoder(username_, name.toStdString(), identity,
          0, *startupSequence_, tokenRequest_, token_, channels_[1].socket.localPort(),
          channels_[2].socket.localPort(), c.localId, c.remoteId));
        requested_ = true; lastAudio_ = elapsed_.elapsed(); return;
      }
      fail("The Icom server did not advertise an IC-705.");
    } else if (p.size() == 80 && requested_) {
      if (Codec::littleEndian32(p, 48) || p[64]) {
        fail(QStringLiteral("IC-705 stream status rejected or closed: error 0x%1, disconnect %2, CI-V port %3, audio port %4.")
          .arg(Codec::littleEndian32(p, 48), 8, 16, QChar('0')).arg(p[64])
          .arg(Codec::bigEndian16(p, 66)).arg(Codec::bigEndian16(p, 70)));
        return;
      }
      if (!channels_[1].port && startupSequence_ &&
          (Codec::bigEndian16(p, 22) != *startupSequence_ ||
           Codec::littleEndian16(p, 26) != tokenRequest_ || Codec::littleEndian32(p, 28) != token_)) return;
      if (channels_[1].port) return;
      channels_[1].port = Codec::bigEndian16(p, 66);
      channels_[2].port = Codec::bigEndian16(p, 70);
      if (!channels_[1].port || !channels_[2].port) { fail("IC-705 returned invalid stream ports."); return; }
      duplexNegotiated_ = transmitEnabled_;
      control(channels_[1], 3); control(channels_[2], 3);
    } else if (p.size() == 64 && authenticated_ && p[21] == 5 && Codec::littleEndian32(p, 48)) {
      fail("IC-705 rejected session token renewal.");
    }
  }
  void receiveCiv(std::span<const std::uint8_t> p) {
    if (p.size() < 21 || p[16] != 0xc1 || Codec::littleEndian16(p, 17) != p.size() - 21) return;
    civCodec_.append(p.subspan(21));
    while (auto frame = civCodec_.takeFrame()) {
      if (frame->source != civAddress_) continue;
      if (frame->destination == controllerAddress && frame->command == 0xfa && txBusy()) {
        releaseTxAudio();
        txGuard_.transportFailure(elapsed_.nsecsElapsed());
      }
      const auto readbackTime = elapsed_.nsecsElapsed();
      const bool validReadback = txReadback_.accept(*frame, readbackTime, civAddress_);
      if (validReadback) civReadbackSeen_ = true;
      if (frame->command == 0x27) {
        if (auto scope = scope_.accept(*frame)) {
          scopeSeenAt_ = elapsed_.elapsed();
          emit panadapterFrame(*scope);
        }
        continue;
      }
      RadioTelemetryUpdate update;
      if (publishToneSetting(*frame)) continue;
      if (validReadback && frame->command == 0x14) {
        update.configuredPowerLevel = txReadback_.powerLevel(readbackTime);
        update.configuredPowerWatts = txReadback_.configuredPowerWatts(readbackTime);
        emit telemetryUpdated(update); continue;
      }
      if (validReadback && frame->command == 0x1a && frame->data[0] == 5) {
        update.dataModeNetworkInput = txReadback_.networkInput(readbackTime);
        emit telemetryUpdated(update); continue;
      }
      if (validReadback && frame->command == 0x15) {
        if (frame->data[0] == 0x11) update.forwardPowerWatts = txReadback_.forwardPowerWatts(readbackTime);
        if (frame->data[0] == 0x12) update.swr = txReadback_.swr(readbackTime);
        if (frame->data[0] == 0x13) update.alcFraction = txReadback_.alcFraction(readbackTime);
        emit telemetryUpdated(update); continue;
      }
      if (frame->command == 0x1c && frame->data.size() == 2 &&
          frame->data[0] == 0 && frame->data[1] <= 1) {
        observedTransmitting_ = frame->data[1] == 1;
        txObservedAt_ = elapsed_.elapsed();
        update.transmitting = observedTransmitting_;
        emit telemetryUpdated(update); continue;
      }
      if (frame->command == 0x0f && frame->data.size() == 1 && frame->data[0] <= 1) {
        update.splitEnabled = frame->data[0] == 1;
        emit telemetryUpdated(update); continue;
      }
      if (frame->command == 0xfa && (pendingFrequency_ || pendingMode_ || pendingDataMode_)) {
        pendingFrequency_.reset(); pendingMode_ = pendingDataMode_ = false;
        emit failure(QStringLiteral("IC-705 rejected the frequency/USB-D mode change."));
        continue;
      }
      if (frame->command == 0 || frame->command == 3) {
        update.mainFrequencyHz = CivCodec::decodeFrequency(frame->data);
        if (pendingFrequency_ && update.mainFrequencyHz == pendingFrequency_)
          pendingFrequency_.reset();
      } else if ((frame->command == 1 || frame->command == 4) && !frame->data.empty()) {
        // Map Icom modes onto the application's normalized K4 mode values.
        const auto mode = frame->data[0]; receivedMode_ = mode;
        if (mode == 1) pendingMode_ = false;
        (void)applyIC705Mode(mode, receivedDataMode_, update);
      } else if (frame->command == 0x1a && frame->data.size() >= 2 && frame->data[0] == 6) {
        receivedDataMode_ = frame->data[1] == 1;
        if (receivedDataMode_) pendingDataMode_ = false;
        if (receivedMode_ == 1) update.mainMode = receivedDataMode_ ? 6 : 2;
      } else if (frame->command == 0x15 && frame->data.size() == 3 && frame->data[0] == 2) {
        if (const auto raw = CivCodec::decodeMeterValue(std::span(frame->data).subspan(1)))
          update.mainSignalDbAboveS9 = CivCodec::ic705SignalDbAboveS9(*raw);
      }
      emit telemetryUpdated(update);
    }
  }
  void receiveAudio(std::span<const std::uint8_t> p) {
    if (p.size() <= 24 || (p.size() - 24) % 2 ||
        Codec::bigEndian16(p, 22) != p.size() - 24) return;
    const auto seq = Codec::littleEndian16(p, 6);
    const auto delta = static_cast<std::uint16_t>(seq - audioSequence_);
    if (audioSeen_ && (delta == 0 || delta >= 0x8000)) return;
    RadioPcmFrame frame; frame.sampleRate = 12000;
    frame.discontinuity = audioSeen_ && (delta != 1 || elapsed_.elapsed() - lastAudio_ > 250);
    frame.droppedPackets = audioSeen_ && delta > 1 ? delta - 1 : 0;
    frame.main.reserve((p.size() - 24) / 2);
    for (std::size_t at = 24; at < p.size(); at += 2)
      frame.main.push_back(static_cast<std::int16_t>(Codec::littleEndian16(p, at)) / 32768.0F);
    const auto duration = static_cast<std::int64_t>(frame.main.size()) * 1000000000LL / frame.sampleRate;
    frame.firstSampleEpochNanoseconds = !audioSeen_ || frame.discontinuity
      ? QDateTime::currentMSecsSinceEpoch() * 1000000LL - duration : nextSampleTime_;
    nextSampleTime_ = frame.firstSampleEpochNanoseconds + duration;
    audioSequence_ = seq; audioSeen_ = true; lastAudio_ = elapsed_.elapsed();
    if (state_ != RadioConnectionState::ready) { setState(RadioConnectionState::ready); emit connected(); }
    emit receiveAudioFrame(frame);
  }
  // 500 ms of audio: the longest it can run on without the guards being checked.
  static constexpr std::size_t txApprovalLookahead{25};
  IC705DatagramWriter writer_;
  IC705AudioDatagramSender audioSender_;
  bool transmitEnabled_{};
  QTimer txTimer_;
  TxSessionGuard txGuard_;
  IC705TxAudioPacer txAudio_;
  std::string txAudioError_;
  std::size_t txPacketsToApprove_{};
  bool txAudioOwnsChannel_{};
  TxSafetySnapshot txRequirements_;
  std::vector<float> txWaveform_;
  Bytes radioIdentity_;
  std::string radioName_;
  std::optional<std::uint16_t> startupSequence_;
  qint64 clockHealthAt_{-1}, txAudioStart_{}, txAudioDrainUntil_{};
  double txGain_{};
  double maximumAlcFraction_{0.1};
  bool txAudioScheduled_{}, txAllowPartialStart_{}, txAudioStarted_{}, txKeyMayBeActive_{}, txErrorReported_{}, duplexNegotiated_{}, rxRestored_{};
  TxReadback txReadback_;
  bool civReadbackSeen_{};
  std::optional<std::uint8_t> receivedMode_;
  std::optional<bool> observedTransmitting_;
  qint64 txObservedAt_{};
  bool pendingMode_{}, pendingDataMode_{}, receivedDataMode_{};
  std::array<Channel, 3> channels_;
  QTimer timer_;
  QElapsedTimer elapsed_;
  QHostAddress address_;
  RadioConnectionState state_{RadioConnectionState::disconnected};
  std::string username_, password_;
  CivCodec civCodec_;
  ScopeAssembler scope_;
  qint64 scopeRequestedAt_{-1}, scopeSeenAt_{};
  Bytes pendingCapabilities_;
  std::optional<std::uint64_t> pendingFrequency_;
  qint64 tuneDeadline_{};
  std::uint32_t token_{};
  std::uint16_t tokenRequest_{}, authSequence_{}, audioSequence_{};
  std::uint8_t civAddress_{ic705Address};
  std::uint64_t generation_{}, ticks_{};
  qint64 lastControl_{}, lastAudio_{}, receiveResumeAt_{}, nextSampleTime_{};
  bool authenticated_{}, requested_{}, audioSeen_{}, closing_{};
};
}  // namespace
std::unique_ptr<RadioEventSource> createIC705NetworkSession(IC705DatagramWriter writer,
                                                          bool enableTransmit,
                                                          IC705AudioDatagramSender audioSender) {
  return std::make_unique<IC705NetworkSession>(std::move(writer), enableTransmit,
                                               std::move(audioSender));
}
}  // namespace shdigi::icom
