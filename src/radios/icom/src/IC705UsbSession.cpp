// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IC705UsbSession.hpp"
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include "shdigi/radios/icom/IC705CivTelemetry.hpp"
#include "shdigi/radios/icom/IcomCivCodec.hpp"
#include "shdigi/radios/icom/IcomTxReadback.hpp"
#include "shdigi/radios/usb/UsbAudioPcm.hpp"
#include "shdigi/radios/usb/UsbSerialPort.hpp"
#include "shdigi/core/TxAudioLevel.hpp"

#include <QDateTime>
#include <deque>
#include <QElapsedTimer>
#include <QTimer>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>

namespace shdigi::icom {
namespace {
constexpr qint64 kMs = 1'000'000;
constexpr qint64 kSecond = 1'000'000'000;
constexpr std::size_t kPacketFrames = 240;  // 20 ms at 12 kHz: one TX guard authorization

qint64 steadyNow() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
QByteArray bytesOf(const Bytes& frame) {
  return QByteArray(reinterpret_cast<const char*>(frame.data()), static_cast<qsizetype>(frame.size()));
}
QString dataInputName(int value) {
  static const char* names[] = {"MIC", "USB", "MIC,USB", "WLAN"};
  return value >= 0 && value <= 3 ? QString::fromLatin1(names[value]) : QString::number(value);
}

// Bounded emergency unkey: PTT off (1C 00 00), then 1C 00 must answer RX.
bool unkeyIc705(usb::UsbSerialPort& port) {
  (void)port.readAvailable();
  if (!port.writeBlocking(bytesOf(CivCodec::buildFrame(ic705Address, 0x1c, Bytes{0, 0})), 100) ||
      !port.writeBlocking(bytesOf(CivCodec::transmitStateQuery(ic705Address)), 100)) return false;
  CivCodec codec;
  QElapsedTimer timeout; timeout.start();
  while (timeout.elapsed() < 400) {
    const auto in = port.readBlocking(35);
    if (in.isEmpty()) continue;
    codec.append(std::span(reinterpret_cast<const std::uint8_t*>(in.constData()),
                           static_cast<std::size_t>(in.size())));
    while (const auto f = codec.takeFrame())
      if (f->source == ic705Address && f->destination == controllerAddress && f->command == 0x1c &&
          f->data.size() == 2 && f->data[0] == 0 && f->data[1] == 0) return true;
  }
  return false;
}

class IC705UsbSession final : public RadioEventSource,
                              public IRadioControl,
                              public IC705TxPreflightSource,
                              public IC705WaveformTransport,
                              public IRadioCwKeyer {
 public:
  IC705UsbSession(std::unique_ptr<usb::UsbRadioEndpoints> endpoints, IC705UsbClock clock)
      : endpoints_(std::move(endpoints)), clock_(std::move(clock)) {
    if (!clock_) clock_ = [] {
      return std::pair<qint64, qint64>{QDateTime::currentMSecsSinceEpoch() * kMs, steadyNow()};
    };
    QObject::connect(endpoints_.get(), &usb::UsbRadioEndpoints::catBytes, this,
                     [this](const QByteArray& bytes) { receiveCiv(bytes); });
    QObject::connect(endpoints_.get(), &usb::UsbRadioEndpoints::audioBlock, this,
                     [this](const std::vector<float>& samples, int rate, qint64 mono) {
                       receiveAudio(samples, rate, mono);
                     });
    QObject::connect(endpoints_.get(), &usb::UsbRadioEndpoints::endpointError, this,
                     [this](const QString& error) { fail(error); });
    timer_.setInterval(100);
    QObject::connect(&timer_, &QTimer::timeout, this, [this] { tick(); });
    txTimer_.setInterval(5);
    txTimer_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&txTimer_, &QTimer::timeout, this, [this] { serviceTransmit(); });
  }
  ~IC705UsbSession() override { disconnect(); }

  // ---- IRadioControl ----
  RadioConnectionState connectionState() const noexcept override { return state_; }
  void connectNetwork(std::string_view, std::uint16_t, std::string_view) override {
    emit failure(QStringLiteral("This IC-705 profile uses USB; choose the Network connection for Wi-Fi."));
  }
  bool connectRadio(const RadioConnectionOptions& options) override {
    if (active() || state_ == RadioConnectionState::connecting) return false;
    const auto baud = options.baudRate;
    if (options.pathId != "usb-audio-cat" || options.serialPort.empty() || options.audioInputId.empty() ||
        (baud != 4800 && baud != 9600 && baud != 19200 && baud != 38400 && baud != 57600 && baud != 115200) ||
        options.mainChannel < 0 || options.mainChannel > 1) {
      emit failure(QStringLiteral("Select the IC-705 USB CI-V port (USB port 1), a supported baud rate "
                                  "and the IC-705 USB audio input in Radio profiles."));
      return false;
    }
    disconnect();
    options_ = options;
    // Which USB channel the IC-705 takes TX audio from is not documented; the
    // same audio goes to both.
    options_.outputChannel = usb::kAllChannels;
    const auto [utc, mono] = clock_();
    clockOffset_ = utc - mono;
    lastCiv_ = lastAudio_ = connectStartedAt_ = mono;
    setState(RadioConnectionState::connecting);
    QString error;
    if (!endpoints_->open(options_, error)) { fail(error); return false; }
    if (state_ != RadioConnectionState::connecting) return false;
    setState(RadioConnectionState::initializing);
    // The last session ended keyed without a confirmed unkey: PTT off first.
    // Transmit stays blocked until a PTT readback shows receive.
    if (unkeyUnconfirmed_) (void)writeCiv(CivCodec::buildFrame(ic705Address, 0x1c, Bytes{0, 0}));
    ticks_ = 0;
    pollStatus();
    pollToneSettings();
    timer_.start();
    return true;
  }
  void disconnect() override {
    if (closing_) return;
    closing_ = true;
    txTimer_.stop(); timer_.stop();
    endpoints_->stopOutput();
    txSamples_.clear();
    if (txBusy() || keyMayBeActive_) {
      // A blocking PTT-off and readback before the port closes. If the radio
      // does not confirm receive, the next connection unkeys it first.
      unkeyUnconfirmed_ = !endpoints_->forceReceive();
      rxRestored_ = !unkeyUnconfirmed_;
      txGuard_ = TxSessionGuard{};
    } else if (active() && scopeRequestedAt_ >= 0) {
      // Stop scope output so CI-V is quiet for the next controller.
      (void)endpoints_->writeCat(bytesOf(CivCodec::buildFrame(ic705Address, 0x27, Bytes{0x11, 0x00})));
    }
    civQueue_.clear(); civInflight_.reset();
    keyMayBeActive_ = false;
    endpoints_->close();
    civCodec_.reset(); scope_.reset(); txReadback_.reset();
    scopeRequestedAt_ = -1; scopeSeenAt_ = 0;
    pendingFrequency_.reset(); pendingMode_ = pendingDataMode_ = false;
    receivedMode_.reset(); receivedDataMode_ = false;
    observedTransmitting_.reset(); txObservedAt_ = 0;
    frequencySeen_ = modeSeen_ = audioSeen_ = civSeen_ = false;
    resetReceiveAudio();
    if (state_ != RadioConnectionState::disconnected) setState(RadioConnectionState::disconnected);
    closing_ = false;
  }
  bool setSecondaryReceiverEnabled(bool enabled) override { return !enabled; }
  bool sendGuardedControl(std::string_view command) override {
    if (state_ != RadioConnectionState::ready) return false;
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
    const auto now = monotonic();
    const bool setter = frequencySet || modeSet || dataSet;
    if (setter && (txBusy() || !observedTransmitting_ || *observedTransmitting_ ||
                   now - txObservedAt_ > 2500 * kMs)) return false;
    if (frequencySet) {
      const auto hz = CivCodec::decodeFrequency(std::span(frame).subspan(5, 5));
      if (!hz || *hz < 100'000 || *hz > 500'000'000) return false;
      pendingFrequency_ = hz;
    }
    if (modeSet) pendingMode_ = true;
    if (dataSet) pendingDataMode_ = true;
    if (setter) tuneDeadline_ = now + 3 * kSecond;
    return writeCiv(frame);
  }
  bool prepareTransmitEnvironment(TransmitEnvironment) override { return false; }

  // ---- IC705TxPreflightSource ----
  TxSessionObservation transmitObservation(const TxSafetySnapshot& requirements) const override {
    auto actual = requirements;
    actual.connected = state_ == RadioConnectionState::ready;
    auto observation = txReadback_.observation(actual, monotonic());
    observation.maximumAlcFraction = maximumAlcFraction_;
    return observation;
  }

  // ---- IRadioWaveformTransport ----
  bool waveformTransmitAvailable() const override {
    return state_ == RadioConnectionState::ready && !options_.audioOutputId.empty() &&
        endpoints_->outputAvailable();
  }
  bool receiveRestored() const override {
    const auto s = txGuard_.state();
    return state_ == RadioConnectionState::ready && rxRestored_ && !unkeyUnconfirmed_ &&
        !txGuard_.shutdownUnconfirmed() &&
        (s == TxSessionState::idle || s == TxSessionState::complete || s == TxSessionState::fault);
  }
  WaveformTransmitState transmitState() const override { return txGuard_.state(); }
  std::string transmitError() const override {
    auto detail = txGuard_.error();
    if (!txDetail_.empty()) detail += detail.empty() ? txDetail_ : ": " + txDetail_;
    return detail;
  }
  std::string transmitReadiness(const TxSafetySnapshot& required) const override {
    if (!waveformTransmitAvailable())
      return "IC-705 TX needs the IC-705 USB audio output; select it in Radio profiles";
    if (txBusy() || !receiveRestored()) return "IC-705 is still restoring receive";
    const auto now = monotonic();
    const auto input = txReadback_.dataInput(now);
    if (input && *input != dataInputUsb)
      return ("IC-705: set MENU › SET › Connectors › MOD Input › DATA MOD to USB (now " +
              dataInputName(*input) + ")").toStdString();
    const auto observation = transmitObservation(required);
    if (!observation.readbackProblems.empty())
      return "IC-705 readback: " + observation.readbackProblems;
    if (!observation.usbData) return "IC-705 must be in USB-D (USB with DATA on)";
    if (observation.split) return "IC-705 split must be off";
    return {};
  }
  void refreshTransmitClockHealth(bool healthy) override {
    txRequirements_.clockHealthy = healthy;
    clockHealthAt_ = monotonic();
  }
  bool startTransmitWaveform(std::span<const float> samples, std::uint32_t sampleRate,
      double gain, const TxSafetySnapshot& requirements, std::int64_t audioStartEpoch,
      bool allowPartialStart) override {
    txDetail_.clear();
    if (state_ != RadioConnectionState::ready || pendingFrequency_ || pendingMode_ || pendingDataMode_)
      return false;
    if (txBusy()) { haltTransmitWaveform(); return false; }
    const auto [utc, now] = clock_();
    if (sampleRate != 12000 || samples.empty() || !std::isfinite(gain) || gain < 0 || gain > 1 ||
        samples.size() > static_cast<std::size_t>(
            maximumTransmitNanoseconds(requirements.route.mode) / kSecond * 12000) ||
        options_.outputLatencyMilliseconds < 0 || options_.outputLatencyMilliseconds > 500) {
      txDetail_ = "Invalid IC-705 waveform, gain or output latency";
      return false;
    }
    for (const float sample : samples)
      if (!std::isfinite(sample) || std::abs(sample) > 1) { txDetail_ = "Invalid IC-705 PCM sample"; return false; }
    if (!audioStartEpoch) audioStartEpoch = utc;
    const qint64 duration = static_cast<qint64>(samples.size()) * kSecond / 12000;
    if (audioStartEpoch < 0 || audioStartEpoch > utc + 2 * kSecond ||
        (utc > audioStartEpoch && utc - audioStartEpoch >= (allowPartialStart ? duration : 100 * kMs))) {
      txDetail_ = "IC-705 slot expired or is too far in the future";
      return false;
    }
    QString error;
    if (!endpoints_->beginOutput(error)) { txDetail_ = error.toStdString(); return false; }
    txRequirements_ = requirements;
    clockHealthAt_ = now;
    txClockOffset_ = utc - now;
    if (!txGuard_.start(transmitObservation(requirements), (samples.size() + kPacketFrames - 1) / kPacketFrames, now)) {
      endpoints_->stopOutput();
      return false;
    }
    txSamples_.assign(samples.begin(), samples.end());
    txGain_ = gain;
    txEpoch_ = audioStartEpoch;
    txPartial_ = allowPartialStart;
    txCursor_ = txFirstCursor_ = 0;
    txPacketsAuthorized_ = 0;
    txAudioStarted_ = txWritten_ = txErrorReported_ = false;
    rxRestored_ = false;
    // Scope data would compete with the TX readbacks on the serial port.
    if (scopeRequestedAt_ >= 0) (void)writeCiv(CivCodec::buildFrame(ic705Address, 0x27, Bytes{0x11, 0x00}));
    scopeRequestedAt_ = -1; scopeSeenAt_ = 0;
    txTimer_.start();
    serviceTransmit();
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
    return true;
  }
  void haltTransmitWaveform() override {
    if (!txBusy()) return;
    endpoints_->stopOutput(); txSamples_.clear();
    txGuard_.halt(monotonic());
    serviceTransmit();
  }

  // ---- IRadioCwKeyer (IC-705 CI-V 0x17; see the network session) ----
  CwKeyerDialect cwDialect() const noexcept override { return CwKeyerDialect::icomCiv; }
  bool cwKeyerReady() const override { return state_ == RadioConnectionState::ready && !txBusy(); }
  bool sendCwText(std::string_view encoded) override {
    if (!cwKeyerReady() || !cwTextAllowed(CwKeyerDialect::icomCiv, encoded)) return false;
    return writeCiv(CivCodec::buildFrame(ic705Address, 0x17, Bytes(encoded.begin(), encoded.end())));
  }
  bool stopCw() override {
    if (state_ != RadioConnectionState::ready) return false;
    return writeCiv(CivCodec::buildFrame(ic705Address, 0x17, Bytes{0xff}));
  }
  bool setCwSpeed(int wpm) override {
    if (!cwKeyerReady()) return false;
    const auto limits = cwKeyerLimits(CwKeyerDialect::icomCiv);
    const int clamped = std::clamp(wpm, limits.minWpm, limits.maxWpm);
    const int level = static_cast<int>(std::lround((clamped - 6) * 255.0 / 42.0));
    const auto bcd = [](int value) { return static_cast<std::uint8_t>(((value / 10) << 4) | (value % 10)); };
    return writeCiv(CivCodec::buildFrame(ic705Address, 0x14,
                                         Bytes{0x0c, bcd(level / 100), bcd(level % 100)}));
  }
  bool selectCwMode() override {
    if (!cwKeyerReady()) return false;
    return writeCiv(CivCodec::buildFrame(ic705Address, 0x06, Bytes{0x03, 0x01})) &&
        writeCiv(CivCodec::modeQuery(ic705Address));
  }

 private:
  bool active() const {
    return state_ == RadioConnectionState::initializing || state_ == RadioConnectionState::ready;
  }
  qint64 monotonic() const { return clock_().second; }
  void setState(RadioConnectionState state) { state_ = state; emit connectionStateChanged(state); }
  void fail(const QString& detail) {
    if (!active() && state_ != RadioConnectionState::connecting) return;
    disconnect();
    auto explanation = detail;
    if (unkeyUnconfirmed_) explanation += "; PTT unconfirmed: check the radio";
    setState(RadioConnectionState::error);
    emit failure(explanation);
  }
  // CI-V goes out one frame at a time: the next frame is written once the
  // radio answers the last (or after 60 ms). Over USB on iPadOS each write is
  // its own USB transfer, and the IC-705 drops most of a back-to-back burst.
  // PTT frames jump the queue and replace any queued PTT frame.
  bool writeCiv(const Bytes& frame) {
    if (!active() || frame.size() < 6) return false;
    // PTT set (1C 00 xx) and PTT readback (1C 00) go first, set before readback:
    // the guard must see PTT confirmed within 100 ms of the slot.
    const auto isPtt = [](const Bytes& f) { return f[4] == 0x1c && f.size() >= 7 && f[5] == 0x00; };
    const auto isPttSet = [](const Bytes& f) { return f[4] == 0x1c && f.size() == 8 && f[5] == 0x00; };
    if (isPtt(frame)) {
      const bool set = isPttSet(frame);
      std::erase_if(civQueue_, [&](const Bytes& f) { return set ? isPttSet(f) : f == frame; });
      auto at = civQueue_.begin();
      while (at != civQueue_.end() && isPtt(*at) && (!set || isPttSet(*at))) ++at;
      if (set) at = civQueue_.begin();
      civQueue_.insert(at, frame);
    } else if (frame[4] == 0x17 || std::find(civQueue_.begin(), civQueue_.end(), frame) == civQueue_.end()) {
      civQueue_.push_back(frame);  // CW text is never merged; repeated queries are
    }
    pumpCiv();
    return true;
  }
  void pumpCiv() {
    if (!active() || civQueue_.empty()) return;
    const auto now = monotonic();
    if (civInflight_ && now - civInflightAt_ < 60 * kMs) return;
    const auto frame = civQueue_.front();
    civQueue_.pop_front();
    civInflight_ = frame[4];
    civInflightAt_ = now;
    const bool ok = endpoints_->writeCat(bytesOf(frame));
    if (!ok && txBusy()) {
      txDetail_ = "a CI-V write to the IC-705 failed";
      txGuard_.transportFailure(now);
    }
  }
  void civAnswered(std::uint8_t command) {
    if (civInflight_ && (command == *civInflight_ || command == 0xfb || command == 0xfa)) {
      civInflight_.reset();
      pumpCiv();
    }
  }
  bool txBusy() const {
    const auto s = txGuard_.state();
    return s == TxSessionState::negotiating || s == TxSessionState::confirmingRoute ||
        s == TxSessionState::keying || s == TxSessionState::streaming || s == TxSessionState::stopping;
  }

  // ---- CI-V polling ----
  bool queryTxRoute() {
    return writeCiv(CivCodec::frequencyQuery(ic705Address)) &&
        writeCiv(CivCodec::modeQuery(ic705Address)) && writeCiv(CivCodec::dataModeQuery(ic705Address)) &&
        writeCiv(CivCodec::splitQuery(ic705Address)) && writeCiv(CivCodec::configuredPowerQuery(ic705Address)) &&
        writeCiv(CivCodec::dataInputQuery(ic705Address)) &&
        writeCiv(CivCodec::meterQuery(ic705Address, 0x11)) &&
        writeCiv(CivCodec::meterQuery(ic705Address, 0x12)) &&
        writeCiv(CivCodec::meterQuery(ic705Address, 0x13)) &&
        writeCiv(CivCodec::transmitStateQuery(ic705Address));
  }
  void pollStatus() {
    (void)(writeCiv(CivCodec::frequencyQuery(ic705Address)) &&
           writeCiv(CivCodec::modeQuery(ic705Address)) &&
           writeCiv(CivCodec::dataModeQuery(ic705Address)) &&
           writeCiv(CivCodec::meterQuery(ic705Address, 2)) &&
           writeCiv(CivCodec::configuredPowerQuery(ic705Address)) &&
           writeCiv(CivCodec::dataInputQuery(ic705Address)) &&
           writeCiv(CivCodec::meterQuery(ic705Address, 0x11)) &&
           writeCiv(CivCodec::meterQuery(ic705Address, 0x12)) &&
           writeCiv(CivCodec::meterQuery(ic705Address, 0x13)) &&
           writeCiv(CivCodec::transmitStateQuery(ic705Address)) &&
           writeCiv(CivCodec::splitQuery(ic705Address)));
  }
  void pollToneSettings() {
    // CW pitch and RTTY mark/shift: the radio's own receive tones.
    (void)(writeCiv(CivCodec::buildFrame(ic705Address, 0x14, Bytes{0x09})) &&
           writeCiv(CivCodec::buildFrame(ic705Address, 0x1a, Bytes{0x05, 0x00, 0x50})) &&
           writeCiv(CivCodec::buildFrame(ic705Address, 0x1a, Bytes{0x05, 0x00, 0x51})));
  }
  void tick() {
    if (!active()) { timer_.stop(); return; }
    const auto now = monotonic();
    if (state_ == RadioConnectionState::initializing && now - connectStartedAt_ > 5 * kSecond) {
      fail(!civSeen_
          ? QStringLiteral("No CI-V reply from the IC-705 (address A4) on %1. Use USB port 1 and check "
                           "MENU › SET › Connectors › CI-V: CI-V Address A4, CI-V USB Port, CI-V USB Baud Rate.")
                .arg(QString::fromStdString(options_.serialPort))
          : QStringLiteral("The IC-705 USB audio input delivered no audio. Check the audio input in Radio profiles."));
      return;
    }
    if (state_ == RadioConnectionState::ready) {
      if (now - lastCiv_ > 3 * kSecond) {
        fail(QStringLiteral("The IC-705 stopped answering CI-V over USB. Check the USB cable."));
        return;
      }
      if (!txBusy() && now - lastAudio_ > 3 * kSecond) {
        fail(QStringLiteral("IC-705 USB audio stopped. Check the USB cable and the audio input."));
        return;
      }
    }
    if ((pendingFrequency_ || pendingMode_ || pendingDataMode_) && now > tuneDeadline_) {
      pendingFrequency_.reset(); pendingMode_ = pendingDataMode_ = false;
      emit failure(QStringLiteral("IC-705 did not confirm the requested frequency/USB-D mode change."));
    }
    ++ticks_;
    pumpCiv();
    if (txBusy()) { (void)queryTxRoute(); return; }
    if (ticks_ % 5 == 0) {
      (void)(writeCiv(CivCodec::transmitStateQuery(ic705Address)) &&
             writeCiv(CivCodec::splitQuery(ic705Address)));
    }
    if (ticks_ % 10 == 0) pollStatus();
    if (ticks_ % 50 == 25) pollToneSettings();
    // Band scope: scope on (27 10 01) and waveform output on (27 11 01),
    // repeated while no waveform arrives.
    if (state_ == RadioConnectionState::ready && ticks_ % 20 == 10 &&
        !pendingFrequency_ && !pendingMode_ && !pendingDataMode_ &&
        now - scopeSeenAt_ > 3 * kSecond &&
        (scopeRequestedAt_ < 0 || now - scopeRequestedAt_ > 5 * kSecond)) {
      scopeRequestedAt_ = now;
      (void)(writeCiv(CivCodec::buildFrame(ic705Address, 0x27, Bytes{0x10, 0x01})) &&
             writeCiv(CivCodec::buildFrame(ic705Address, 0x27, Bytes{0x11, 0x01})));
    }
  }
  void maybeReady() {
    if (state_ == RadioConnectionState::initializing && frequencySeen_ && modeSeen_ && audioSeen_) {
      setState(RadioConnectionState::ready);
      emit connected();
    }
  }

  // ---- CI-V receive ----
  std::deque<Bytes> civQueue_;
  std::optional<std::uint8_t> civInflight_;
  qint64 civInflightAt_{};

  void receiveCiv(const QByteArray& bytes) {
    if (!active()) return;
    civCodec_.append(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                               static_cast<std::size_t>(bytes.size())));
    while (auto frame = civCodec_.takeFrame()) {
      // Echoes of our own frames (CI-V USB Echo Back) come from the controller address.
      if (frame->source != ic705Address) continue;
      civAnswered(frame->command);
      const auto now = monotonic();
      lastCiv_ = now; civSeen_ = true;
      if (frame->destination == controllerAddress && frame->command == 0xfa && txBusy()) {
        txDetail_ = "the IC-705 rejected a CI-V command";
        txGuard_.transportFailure(now);
      }
      const bool validReadback = txReadback_.accept(*frame, now, ic705Address);
      if (frame->command == 0x27) {
        if (auto scope = scope_.accept(*frame)) {
          scopeSeenAt_ = now;
          emit panadapterFrame(*scope);
        }
        continue;
      }
      RadioTelemetryUpdate update;
      if (decodeIC705ToneSetting(*frame, update)) {
        if (update.cwPitchHz || update.rttyMarkHz || update.rttyShiftHz) emit telemetryUpdated(update);
        continue;
      }
      if (validReadback && frame->command == 0x14) {
        update.configuredPowerLevel = txReadback_.powerLevel(now);
        update.configuredPowerWatts = txReadback_.configuredPowerWatts(now);
        emit telemetryUpdated(update); continue;
      }
      if (validReadback && frame->command == 0x1a && frame->data[0] == 5) {
        update.dataModeNetworkInput = txReadback_.networkInput(now);
        emit telemetryUpdated(update); continue;
      }
      if (validReadback && frame->command == 0x15) {
        if (frame->data[0] == 0x11) update.forwardPowerWatts = txReadback_.forwardPowerWatts(now);
        if (frame->data[0] == 0x12) update.swr = txReadback_.swr(now);
        if (frame->data[0] == 0x13) update.alcFraction = txReadback_.alcFraction(now);
        emit telemetryUpdated(update); continue;
      }
      if (frame->command == 0x1c && frame->data.size() == 2 &&
          frame->data[0] == 0 && frame->data[1] <= 1) {
        observedTransmitting_ = frame->data[1] == 1;
        txObservedAt_ = now;
        if (unkeyUnconfirmed_ && !*observedTransmitting_) { unkeyUnconfirmed_ = false; rxRestored_ = true; }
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
      if ((frame->command == 0 || frame->command == 3) && frame->data.size() == 5) {
        update.mainFrequencyHz = CivCodec::decodeFrequency(frame->data);
        if (update.mainFrequencyHz) frequencySeen_ = true;
        if (pendingFrequency_ && update.mainFrequencyHz == pendingFrequency_) pendingFrequency_.reset();
      } else if ((frame->command == 1 || frame->command == 4) && !frame->data.empty()) {
        const auto mode = frame->data[0]; receivedMode_ = mode; modeSeen_ = true;
        if (mode == 1) pendingMode_ = false;
        (void)applyIC705Mode(mode, receivedDataMode_, update);
      } else if (frame->command == 0x1a && frame->data.size() >= 2 && frame->data[0] == 6) {
        receivedDataMode_ = frame->data[1] == 1;
        if (receivedDataMode_) pendingDataMode_ = false;
        if (receivedMode_ == 1) update.mainMode = receivedDataMode_ ? 6 : 2;
      } else if (frame->command == 0x15 && frame->data.size() == 3 && frame->data[0] == 2) {
        if (const auto raw = CivCodec::decodeMeterValue(std::span(frame->data).subspan(1)))
          update.mainSignalDbAboveS9 = CivCodec::ic705SignalDbAboveS9(*raw);
      } else {
        continue;
      }
      emit telemetryUpdated(update);
      maybeReady();
    }
  }

  // ---- USB audio receive: stereo 12/48 kHz to 12 kHz mono (the IC-705 has one receiver) ----
  void resetReceiveAudio() {
    rate_ = 0; expectedMono_ = 0; inputCount_ = 0; history_ = {}; discontinuity_ = true;
  }
  void receiveAudio(const std::vector<float>& samples, int rate, qint64 mono) {
    if (!active()) return;
    if ((rate != 12000 && rate != 48000) || samples.empty() || samples.size() % 2) {
      fail(QStringLiteral("IC-705 USB audio must be 12 or 48 kHz")); return;
    }
    for (const float s : samples) if (!std::isfinite(s)) { fail(QStringLiteral("Invalid IC-705 USB PCM sample")); return; }
    const auto [utcNow, steadyNow] = clock_();
    const auto offset = utcNow - steadyNow;
    if (rate_ != rate || std::abs(offset - clockOffset_) > 100 * kMs ||
        (expectedMono_ && std::abs(mono - expectedMono_) > 2 * kMs)) {
      inputCount_ = 0; history_ = {}; streamEpoch_ = mono + offset;
      discontinuity_ = true; rate_ = rate; clockOffset_ = offset;
    }
    expectedMono_ = mono + static_cast<qint64>(samples.size() / 2) * kSecond / rate;
    lastAudio_ = steadyNow;
    if (txBusy()) { discontinuity_ = true; return; }
    const auto& taps = usb::decimationTaps48k();
    const int channel = options_.mainChannel;
    RadioPcmFrame frame;
    frame.sampleRate = 12000;
    frame.discontinuity = discontinuity_;
    bool first = true;
    for (std::size_t i = 0; i < samples.size() / 2; ++i, ++inputCount_) {
      history_[inputCount_ % 63] = samples[i * 2 + channel];
      float output = 0;
      if (rate == 48000) {
        if (inputCount_ < 64 || inputCount_ % 4) continue;
        double sum = 0;
        for (int j = 0; j < 63; ++j) sum += taps[j] * history_[(inputCount_ - j) % 63];
        output = static_cast<float>(sum);
      } else {
        output = samples[i * 2 + channel];
      }
      if (first) {
        frame.firstSampleEpochNanoseconds = streamEpoch_ +
            (static_cast<qint64>(inputCount_) - (rate == 48000 ? 31 : 0)) * kSecond / rate;
        first = false;
      }
      frame.main.push_back(output);
    }
    if (frame.main.empty()) return;
    audioSeen_ = true;
    maybeReady();
    if (state_ == RadioConnectionState::ready) { discontinuity_ = false; emit receiveAudioFrame(frame); }
  }

  // ---- Transmit ----
  TxSessionObservation currentTxObservation(qint64 utc, qint64 now) const {
    auto requirements = txRequirements_;
    requirements.clockHealthy = requirements.clockHealthy && clockHealthAt_ >= 0 &&
        now >= clockHealthAt_ && now - clockHealthAt_ <= TxSessionGuard::freshnessLimit &&
        std::abs((utc - now) - txClockOffset_) <= 100 * kMs;
    return transmitObservation(requirements);
  }
  void failTransmit(const std::string& detail, qint64 now) {
    if (txDetail_.empty()) txDetail_ = detail;
    endpoints_->stopOutput(); txSamples_.clear();
    txGuard_.transportFailure(now);
  }
  void serviceTransmit() {
    if (closing_ || state_ != RadioConnectionState::ready) return;
    pumpCiv();
    const auto [utc, now] = clock_();
    if (const auto action = txGuard_.poll(currentTxObservation(utc, now), now)) {
      switch (*action) {
        case TxSessionAction::negotiate:
          // USB audio needs no stream negotiation.
          txGuard_.negotiationReply(txGuard_.attempt(), true);
          break;
        case TxSessionAction::queryRoute:
          (void)queryTxRoute();
          break;
        case TxSessionAction::key:
          keyMayBeActive_ = true;
          (void)(writeCiv(CivCodec::buildFrame(ic705Address, 0x1c, Bytes{0, 1})) && queryTxRoute());
          break;
        case TxSessionAction::forceReceive:
          endpoints_->stopOutput(); txSamples_.clear();
          (void)(writeCiv(CivCodec::buildFrame(ic705Address, 0x1c, Bytes{0, 0})) && queryTxRoute());
          break;
      }
    }
    const auto state = txGuard_.state();
    if (state == TxSessionState::streaming) {
      streamAudio(utc, now);
    } else if (state == TxSessionState::stopping) {
      endpoints_->stopOutput(); txSamples_.clear();
    } else if (state == TxSessionState::complete || state == TxSessionState::fault) {
      endpoints_->stopOutput(); txSamples_.clear();
      if (txGuard_.shutdownUnconfirmed()) {
        fail(QStringLiteral("IC-705 RX shutdown was not confirmed; transmit session closed.")); return;
      }
      keyMayBeActive_ = false;
      if (!rxRestored_) { rxRestored_ = true; resetReceiveAudio(); }
      if (!txErrorReported_ && !txGuard_.error().empty()) {
        txErrorReported_ = true;
        emit failure(QString::fromStdString(transmitError()));
      }
      txTimer_.stop();
    }
  }
  void streamAudio(qint64 utc, qint64 now) {
    const qint64 latency = options_.outputLatencyMilliseconds * kMs;
    if (!txAudioStarted_) {
      // PTT is confirmed; audio starts on the slot.
      if (utc + latency < txEpoch_) return;
      const qint64 elapsed = utc + latency - txEpoch_;
      txCursor_ = static_cast<std::size_t>(elapsed * 12000 / kSecond);
      if ((!txPartial_ && elapsed > 100 * kMs) || txCursor_ >= txSamples_.size()) {
        failTransmit("IC-705 slot expired during PTT confirmation", now); return;
      }
      txFirstCursor_ = txCursor_; txStreamStarted_ = txLastTick_ = now; txAudioStarted_ = true;
      txDrainDeadline_ = now + static_cast<qint64>(txSamples_.size() - txCursor_) * kSecond / 12000 +
          latency + 500 * kMs;
    }
    const auto tickGap = now - txLastTick_;
    txLastTick_ = now;
    if (tickGap > 100 * kMs && txWritten_) { failTransmit("IC-705 audio pacing deadline missed", now); return; }
    if (endpoints_->outputUnderrun() && txCursor_ < txSamples_.size() && txWritten_) {
      failTransmit("IC-705 USB output underrun", now); return;
    }
    if (txCursor_ == txSamples_.size()) {
      // All audio queued: keep every guard live while the codec drains.
      if (endpoints_->outputQueuedFrames() == 0 && now >= txDrainDeadline_ - 500 * kMs) txGuard_.finish(now);
      else if (now >= txDrainDeadline_) failTransmit("IC-705 USB output did not drain", now);
      return;
    }
    // Keep no more than the endpoint's lead ahead; a late event never sends a backlog.
    const qint64 lead = std::max<qint64>(480, endpoints_->outputLeadFrames());
    const auto queued = endpoints_->outputQueuedFrames();
    if (queued < 0 || queued > lead * 3 / 2) { failTransmit("IC-705 USB queue depth invalid", now); return; }
    if (now >= txDrainDeadline_) {
      failTransmit(txWritten_ ? "IC-705 USB output stalled" : "IC-705 USB output accepted no audio", now); return;
    }
    const qint64 ahead = (now - txStreamStarted_) * 12000 / kSecond + lead -
        static_cast<qint64>(txCursor_ - txFirstCursor_);
    const qint64 count = std::min<qint64>({lead / 2, lead - queued, ahead, endpoints_->outputCapacityFrames(),
                                           static_cast<qint64>(txSamples_.size() - txCursor_)});
    if (count <= 0) return;
    // One guard authorization per 20 ms of audio, counted from the first sent sample.
    const auto packets = (txCursor_ + static_cast<std::size_t>(count) - txFirstCursor_ + kPacketFrames - 1) / kPacketFrames;
    const auto observation = currentTxObservation(utc, now);
    while (txPacketsAuthorized_ < packets) {
      if (!txGuard_.authorizeAudio(observation, now)) { endpoints_->stopOutput(); txSamples_.clear(); return; }
      ++txPacketsAuthorized_;
    }
    std::vector<float> chunk(static_cast<std::size_t>(count));
    for (qint64 i = 0; i < count; ++i) chunk[i] = static_cast<float>(txSamples_[txCursor_ + i] * txGain_);
    if (!endpoints_->writeOutput(chunk)) { failTransmit("IC-705 USB output write failed", now); return; }
    txCursor_ += static_cast<std::size_t>(count);
    txWritten_ = true;
  }

  std::unique_ptr<usb::UsbRadioEndpoints> endpoints_;
  IC705UsbClock clock_;
  RadioConnectionOptions options_;
  RadioConnectionState state_{RadioConnectionState::disconnected};
  QTimer timer_, txTimer_;
  CivCodec civCodec_;
  ScopeAssembler scope_;
  TxReadback txReadback_{dataInputUsb};
  TxSessionGuard txGuard_;
  TxSafetySnapshot txRequirements_;
  std::vector<float> txSamples_;
  std::string txDetail_;
  std::size_t txCursor_{}, txFirstCursor_{}, txPacketsAuthorized_{};
  double txGain_{}, maximumAlcFraction_{0.1};
  qint64 txEpoch_{}, txClockOffset_{}, clockHealthAt_{-1}, txStreamStarted_{}, txLastTick_{}, txDrainDeadline_{};
  bool txPartial_{}, txAudioStarted_{}, txWritten_{}, txErrorReported_{}, keyMayBeActive_{}, rxRestored_{true},
      unkeyUnconfirmed_{};
  std::optional<std::uint64_t> pendingFrequency_;
  bool pendingMode_{}, pendingDataMode_{}, receivedDataMode_{};
  std::optional<std::uint8_t> receivedMode_;
  std::optional<bool> observedTransmitting_;
  qint64 txObservedAt_{}, tuneDeadline_{};
  qint64 scopeRequestedAt_{-1}, scopeSeenAt_{};
  qint64 lastCiv_{}, lastAudio_{}, connectStartedAt_{}, clockOffset_{}, expectedMono_{}, streamEpoch_{};
  std::uint64_t ticks_{}, inputCount_{};
  int rate_{};
  std::array<float, 63> history_{};
  bool frequencySeen_{}, modeSeen_{}, audioSeen_{}, civSeen_{}, discontinuity_{true}, closing_{};
};
}  // namespace

std::unique_ptr<usb::UsbRadioEndpoints> createIC705UsbEndpoints() {
  return usb::createUsbRadioEndpoints({.name = QStringLiteral("IC-705"), .emergencyUnkey = unkeyIc705});
}

std::unique_ptr<RadioEventSource> createIC705UsbSession(
    std::unique_ptr<usb::UsbRadioEndpoints> endpoints, IC705UsbClock clock) {
  return std::make_unique<IC705UsbSession>(std::move(endpoints), std::move(clock));
}

}  // namespace shdigi::icom
