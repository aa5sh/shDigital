// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include "shdigi/core/TxAudioLevel.hpp"
#include <QDateTime>
#include <QRegularExpression>
#include <chrono>
#include <cmath>
#include <numbers>

namespace shdigi::yaesu {
namespace {
qint64 monoNow() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool active(RadioConnectionState s) {
  return s == RadioConnectionState::initializing || s == RadioConnectionState::ready;
}
// 63-tap windowed sinc: 5 kHz cutoff at 48 kHz, anti-alias before /4.
const auto taps = [] {
  std::array<double, 63> result{};
  double sum = 0;
  for (int i = 0; i < 63; ++i) {
    const int n = i - 31;
    result[i] = (n == 0 ? 10000.0 / 48000.0 :
      std::sin(2 * std::numbers::pi * 5000 * n / 48000) / (std::numbers::pi * n)) *
      (0.54 - 0.46 * std::cos(2 * std::numbers::pi * i / 62));
    sum += result[i];
  }
  for (auto& v : result) v /= sum;
  return result;
}();
}
const RadioCapabilities& FTX1Descriptor::capabilities() const noexcept {
  static const RadioCapabilities value{
    .receivers = {{"main", "Main", ReceiverRole::main}, {"sub", "Sub", ReceiverRole::sub}},
    .independentReceiverTuning = true, .serialCat = true, .meters = true,
    .localRxAudio = true, .localTxAudio = true, .rawSignalMaximum = 255, .alcReference = 64,
    // Measured 2026-12-13: raw 15-16 while transmitting with the radio's ALC
    // meter at zero; ~21 still reads almost zero.
    .alcIdle = 16};
  return value;
}
RadioRoutePlan FTX1Descriptor::buildRoutePlan(const RadioRouteSnapshot& saved, const TxRouteIntent& intent) const {
  if (!saved.complete || !saved.transmitReceiverIndex || intent.radio!="yaesu.ftx1" ||
      (intent.receiver!="main" && intent.receiver!="sub"))
    return {.error="FTX-1 route snapshot is incomplete"};
  const bool sub=intent.receiver=="sub";
  const int mode=sub ? saved.subMode : saved.mainMode;
  if (mode<1 || mode>18 || *saved.transmitReceiverIndex<0 || *saved.transmitReceiverIndex>1 ||
      intent.vfoOrSlice!=(sub ? "B" : "A") ||
      (sub ? saved.subFrequencyHz : saved.mainFrequencyHz)!=intent.dialFrequencyHz ||
      !amateurEmissionAllowed(intent.dialFrequencyHz,intent.audioFrequencyHz,intent.mode))
    return {.error="Invalid FTX-1 transmit route"};
  const char modeChar=mode<10 ? '0'+mode : 'A'+mode-10;
  return {.snapshot=saved, .intent=intent,
    .prepareCommands={sub ? "FT1;" : "FT0;",sub ? "MD1C;" : "MD0C;"},
    .confirmationQueries={"FT;",sub ? "FB;" : "FA;",sub ? "MD1;" : "MD0;","EX010413;","EX010418;"},
    .restoreCommands={*saved.transmitReceiverIndex ? "FT1;" : "FT0;",std::string(sub ? "MD1" : "MD0")+modeChar+';'}};
}
bool FTX1Descriptor::routeMatches(const RadioRouteSnapshot& current, const TxRouteIntent& intent) const {
  const bool sub=intent.receiver=="sub";
  return intent.radio=="yaesu.ftx1" && (sub || intent.receiver=="main") &&
    current.complete && current.transmitReceiverIndex==std::optional<int>(sub ? 1 : 0) &&
    (sub ? current.subMode : current.mainMode)==12 &&
    (sub ? current.subFrequencyHz : current.mainFrequencyHz)==intent.dialFrequencyHz &&
    intent.vfoOrSlice==(sub ? "B" : "A");
}
RadioControlPlan FTX1Descriptor::tuneReceiver(std::string_view receiver, std::uint64_t hz,
                                              bool selectDataMode) const {
  if ((receiver != "main" && receiver != "sub") || hz < 30000 || hz > 470000000)
    return {.error = "Invalid FTX-1 receiver or frequency"};
  const auto prefix = receiver == "main" ? "FA" : "FB";
  const auto mode = receiver == "main" ? "MD0" : "MD1";
  const auto frequency = (QString::fromLatin1(prefix) + QString::number(hz).rightJustified(9, '0') + ';').toStdString();
  if (!selectDataMode) return {.commands = {frequency}, .confirmationQueries = {std::string(prefix) + ";"}};
  return {.commands = {(QString::fromLatin1(prefix) + QString::number(hz).rightJustified(9, '0') + ';').toStdString(),
                       std::string(mode) + "C;"},
          .confirmationQueries = {std::string(prefix) + ";", std::string(mode) + ";"}};
}
const FTX1Descriptor& ftx1Descriptor() { static FTX1Descriptor d; return d; }
FTX1Session::FTX1Session(std::unique_ptr<FTX1Endpoints> endpoints, Clock clock)
  : endpoints_(std::move(endpoints)), clock_(std::move(clock)) {
  if (!clock_) clock_ = [] { return std::pair<qint64,qint64>{QDateTime::currentMSecsSinceEpoch() * 1000000LL, monoNow()}; };
  connect(endpoints_.get(), &FTX1Endpoints::catBytes, this, &FTX1Session::receiveCat);
  connect(endpoints_.get(), &FTX1Endpoints::audioBlock, this, &FTX1Session::receiveAudio);
  connect(endpoints_.get(), &FTX1Endpoints::endpointError, this, &FTX1Session::fail);
  commandTimer_.setInterval(55); // Existing Xojo/Hamlib post-write pacing.
  connect(&commandTimer_, &QTimer::timeout, this, &FTX1Session::serviceCat);
  txTimer_.setInterval(5); txTimer_.setTimerType(Qt::PreciseTimer);
  connect(&txTimer_, &QTimer::timeout, this, &FTX1Session::serviceTransmit);
  deadline_.setSingleShot(true); deadline_.setInterval(3000);
  connect(&deadline_, &QTimer::timeout, this, [this] { fail("FTX-1 initialization timed out: verify CAT-1, firmware >= 1.08 and stereo USB capture"); });
  watchdog_.setInterval(500);
  connect(&watchdog_, &QTimer::timeout, this, [this] {
    const auto now = clock_().second;
    if (now - lastCat_ > 3000000000LL || (!txBusy() && now - lastAudio_ > 3000000000LL))
      fail("FTX-1 CAT or USB audio stopped; reconnect the devices");
  });
}
FTX1Session::~FTX1Session() { disconnect(); }
void FTX1Session::state(RadioConnectionState s) { state_ = s; emit connectionStateChanged(s); }
void FTX1Session::fail(const QString& detail) {
  if (!active(state_) && state_ != RadioConnectionState::connecting) return;
  disconnecting_=true;
  const bool wasTransmitting=txBusy();
  disconnect(); disconnecting_=false;
  QString explanation=detail;
  if (wasTransmitting && shutdownUnconfirmed_) explanation+="; PTT unconfirmed: check the radio";
  if (wasTransmitting) { txState_=WaveformTransmitState::fault; rxRestored_=false; txError_=explanation.toStdString(); }
  state(RadioConnectionState::error); emit failure(explanation);
}
void FTX1Session::connectNetwork(std::string_view, std::uint16_t, std::string_view) {
  emit failure("FTX-1 requires USB Audio/CAT");
}
bool FTX1Session::connectRadio(const RadioConnectionOptions& options) {
  if (active(state_) || state_ == RadioConnectionState::connecting) return false;
  if (options.pathId != "usb-audio-cat" || options.serialPort.empty() || options.audioInputId.empty() ||
      (options.baudRate != 4800 && options.baudRate != 9600 && options.baudRate != 19200 &&
       options.baudRate != 38400 && options.baudRate != 115200) ||
      options.mainChannel < 0 || options.mainChannel > 1 || options.subChannel < 0 ||
      options.subChannel > 1 || options.mainChannel == options.subChannel) {
    emit failure("Select FTX-1 Enhanced CAT-1 port, supported baud and stereo USB input device"); return false;
  }
  disconnect(); options_ = options;
  // The FTX-1 takes TX audio from the left USB channel. Audio on the right
  // still keys power but arrives distorted (measured 2026-12-13: -16 dB
  // skirt vs -42 dB on the left), so the channel is not a choice.
  options_.outputChannel = 0;
  const auto [utc, mono] = clock_(); clockOffset_ = utc - mono;
  lastCat_ = lastAudio_ = mono;
  state(RadioConnectionState::connecting);
  QString error;
  if (!endpoints_->open(options_, error)) {
    if (state_ == RadioConnectionState::connecting) fail(error);
    return false;
  }
  if (state_ != RadioConnectionState::connecting) return false;
  state(RadioConnectionState::initializing);
  poll(); commandTimer_.start(); deadline_.start(); watchdog_.start(); return true;
}
void FTX1Session::disconnect() {
  commandTimer_.stop(); deadline_.stop(); watchdog_.stop(); txTimer_.stop();
  endpoints_->stopOutput();
  const bool wasTransmitting=txBusy() || keyMayBeActive_;
  const bool unkeyConfirmed=!wasTransmitting || endpoints_->forceReceive();
  // Best effort: put a fake-it dial back before the port closes.
  if (wasTransmitting && fakeShift_) endpoints_->writeCat(dialCommand(txRequirements_.route.dialFrequencyHz));
  shutdownUnconfirmed_=!unkeyConfirmed;
  endpoints_->close(); resetTransmit();
  if (!unkeyConfirmed && !disconnecting_) emit failure("FTX-1 disconnected with PTT unconfirmed; check the radio");
  incoming_.clear(); commands_.clear(); discarding_ = false; readbacks_ = 0;
  audioSeen_ = false; rate_ = 0; inputCount_ = 0; expectedMono_ = 0; discontinuity_ = true; history_ = {};
  if (state_ != RadioConnectionState::disconnected) state(RadioConnectionState::disconnected);
}
void FTX1Session::serviceCat() {
  if (!active(state_)) return;
  if (commands_.empty()) { poll(); return; }
  const auto command=commands_.front(); commands_.pop_front();
  if (!txWrite(command)) fail("FTX-1 CAT write failed");
}
void FTX1Session::poll() {
  if (!active(state_)) return;
  if (txBusy() && txState_==WaveformTransmitState::streaming) {
    // Forward power and ALC every fourth command (~220 ms) so level
    // calibration sees ALC climb as soon as power does; every route readback
    // still refreshes well inside 2.5 s (16 commands, ~880 ms).
    for (auto cmd : {"TX;","RM5;","RM4;","FT;","RM5;","RM4;",txReceiver_ ? "FB;" : "FA;","RM6;",
                    "RM5;","RM4;",txReceiver_ ? "MD1;" : "MD0;","PC;","RM5;","RM4;","EX010413;","EX010418;"})
      commands_.emplace_back(cmd);
  } else if (txBusy()) {
    for (auto cmd : {"FT;",txReceiver_ ? "FB;" : "FA;",txReceiver_ ? "MD1;" : "MD0;",
                    "EX010413;","EX010418;","TX;","RM4;","RM6;","PC;","RM5;"}) commands_.emplace_back(cmd);
  } else {
    for (auto cmd : {"FA;","FB;","MD0;","MD1;","RM0;","TX;","FT;","EX010413;","EX010418;","RM4;","RM6;","PC;","RM5;"}) commands_.emplace_back(cmd);
    // CW pitch and RTTY mark/shift (MENU 05-14, 05-15): the radio's own tones.
    if (pollCycles_++ % 10 == 0)
      for (auto cmd : {"KP;","EX010514;","EX010515;"}) commands_.emplace_back(cmd);
  }
}
bool FTX1Session::setSecondaryReceiverEnabled(bool enabled) { subEnabled_ = enabled; return true; }
bool FTX1Session::sendGuardedControl(std::string_view command) {
  if (state_ != RadioConnectionState::ready || txBusy() || !rxRestored_ || commands_.size() >= 64) return false;
  const QString cmd = QString::fromLatin1(command.data(), command.size());
  // Receive-only allowlist. No arbitrary CAT, PTT, power, VOX or menu writes.
  static const QRegularExpression allowed("^(F[AB](?:[0-9]{9})?|MD[01]C?);$");
  if (!allowed.match(cmd).hasMatch()) return false;
  if ((cmd.startsWith("FA") || cmd.startsWith("FB")) && cmd.size() > 3) {
    const auto hz = cmd.mid(2,9).toULongLong(); if (hz < 30000 || hz > 470000000) return false;
  }
  commands_.push_back(cmd.toLatin1()); return true;
}
bool FTX1Session::cwKeyerReady() const {
  return state_ == RadioConnectionState::ready && !txBusy() && rxRestored_ && commands_.size() < 60;
}
bool FTX1Session::sendCwText(std::string_view encoded) {
  if (!cwKeyerReady() || !cwTextAllowed(CwKeyerDialect::yaesuMemory, encoded)) return false;
  commands_.push_back("KM" + QByteArray::number(kCwMemory) +
                      QByteArray(encoded.data(), static_cast<qsizetype>(encoded.size())) + ';');
  commands_.push_back("KY0" + QByteArray::number(kCwMemory) + ';');
  return true;
}
bool FTX1Session::stopCw() {
  if (state_ != RadioConnectionState::ready) return false;
  commands_.push_front("KY00;");
  return true;
}
bool FTX1Session::setCwSpeed(int wpm) {
  if (!cwKeyerReady()) return false;
  const auto limits = cwKeyerLimits(CwKeyerDialect::yaesuMemory);
  commands_.push_back(QByteArray("KS") +
      QByteArray::number(std::clamp(wpm, limits.minWpm, limits.maxWpm)).rightJustified(3, '0') + ';');
  return true;
}
bool FTX1Session::selectCwMode() {
  if (!cwKeyerReady()) return false;
  commands_.push_back("MD03;");  // CW-U on the main side
  commands_.push_back("MD0;");
  return true;
}
void FTX1Session::maybeReady() {
  if (state_ == RadioConnectionState::initializing && readbacks_ == 15 && audioSeen_) {
    deadline_.stop(); state(RadioConnectionState::ready); emit connected();
  }
}
void FTX1Session::receiveCat(const QByteArray& bytes) {
  if (!active(state_)) return;
  for (const char c : bytes) {
    if (c != ';') {
      if (!discarding_) incoming_ += c;
      if (incoming_.size() > 128) { incoming_.clear(); discarding_ = true; }
      continue;
    }
    if (discarding_) { discarding_ = false; continue; }
    const auto f = incoming_.trimmed(); incoming_.clear();
    RadioTelemetryUpdate update;
    bool valid = false;
    auto digits = [](QByteArrayView d) { if (d.empty()) return false; for (char v : d) if (v < '0' || v > '9') return false; return true; };
    if (f.size() == 11 && (f.startsWith("FA") || f.startsWith("FB")) && digits(QByteArrayView(f).sliced(2))) {
      const auto hz = f.mid(2).toULongLong();
      if (hz >= 30000 && hz <= 470000000) {
        const int rx=f[1]=='A' ? 0 : 1;
        frequencies_[rx]=hz; frequencyAt_[rx]=clock_().second;
        if (rx==txReceiver_) txReadback(frequencyBit);
        // A fake-it dial is internal to the transmission: the app keeps the
        // route dial, so it sees no retune and does not revalidate TX.
        const bool shifted=txBusy() && fakeShift_ && rx==txReceiver_;
        if (!shifted && rx==0) { update.mainFrequencyHz = hz; readbacks_ |= 1; }
        else if (!shifted) { update.subFrequencyHz = hz; readbacks_ |= 2; }
        valid = true;
      }
    } else if (f.size() == 4 && f.startsWith("MD") && (f[2] == '0' || f[2] == '1') && QByteArray("123456789ABCDEFHI").contains(f[3])) {
      const int mode = f[3] <= '9' ? f[3] - '0' : f[3] - 'A' + 10;
      const int rx=f[2]-'0'; modes_[rx]=mode; modeAt_[rx]=clock_().second;
      if (rx==txReceiver_) txReadback(modeBit);
      if (f[2] == '0') {
        update.mainMode = mode; readbacks_ |= 4;
        // RTTY-L works like LSB (space above mark in the audio), RTTY-U swaps.
        update.rttyRadioMode = mode == 6 || mode == 9;
        if (mode == 6 || mode == 9) update.rttySpaceAboveMark = mode == 6;
      }
      else { update.subMode = mode; readbacks_ |= 8; }
      valid = true;
    } else if (f.size() == 4 && f.startsWith("KP") && digits(QByteArrayView(f).sliced(2))) {
      const int step = f.mid(2).toInt();
      if (step <= 75) { update.cwPitchHz = 300 + step * 10; valid = true; }
    } else if (f.size() == 9 && f.startsWith("EX010514") && (f[8] == '0' || f[8] == '1')) {
      update.rttyMarkHz = f[8] == '0' ? 1275 : 2125; valid = true;
    } else if (f.size() == 9 && f.startsWith("EX010515") && f[8] >= '0' && f[8] <= '3') {
      static constexpr int shifts[] = {170, 200, 425, 850};
      update.rttyShiftHz = shifts[f[8] - '0']; valid = true;
    } else if ((f.size() == 9 || f.size() == 8) && f.startsWith("RM0") && digits(QByteArrayView(f).sliced(3))) {
      const int main = f.mid(3,3).toInt(), sub = f.mid(6).toInt();
      if (main <= 255 && sub <= 255) { update.mainSignalLevel = main; update.subSignalLevel = sub; valid = true; }
    } else if (f == "TX0" || f == "TX1" || f == "TX2") {
      ptt_={clock_().second,f!="TX0"}; txReadback(pttBit);
      update.transmitting = f != "TX0"; valid = true;
    } else if (f=="FT0" || f=="FT1") {
      txVfo_={clock_().second,f[2]-'0'}; txReadback(vfoBit);
      update.transmitReceiverIndex=txVfo_.value; valid=true;
    } else if (f.size()==9 && f.startsWith("EX010413") && f[8]>='0' && f[8]<='3') {
      usbInput_={clock_().second,f[8]-'0'}; txReadback(usbBit);
      update.dataModeUsbInput=usbInput_.value==1; valid=true;
    } else if (f.size()==12 && f.startsWith("EX010418") && digits(QByteArrayView(f).sliced(8))) {
      const int shift=f.mid(8).toInt();
      if (shift<=3000) { dataShift_={clock_().second,shift}; txReadback(shiftBit); valid=true; }
    } else if (f.size()>=6 && f.size()<=12 && f.startsWith("PC") && (f[2]=='1' || f[2]=='2')) {
      static const QRegularExpression powerPattern("^[0-9]+(?:\\.[0-9]+)?$");
      const auto power=QString::fromLatin1(f.mid(3));
      if (powerPattern.match(power).hasMatch() && power.toDouble()>0) {
        powerHead_={clock_().second,f[2]-'0'}; powerAt_=clock_().second;
        txReadback(powerBit); update.configuredPowerWatts=power.toDouble(); valid=true;
      }
    } else if ((f.size()==6 || f.size()==8 || f.size()==9) &&
               (f.startsWith("RM4") || f.startsWith("RM5") || f.startsWith("RM6")) &&
               digits(QByteArrayView(f).sliced(3))) {
      const int raw=f.mid(3,3).toInt();
      if (raw<=255 && (f.size()==6 || f.mid(6).toInt()==0)) {
        if (f[2]=='4') { alc_={clock_().second,raw}; txReadback(alcBit); update.alcLevel=raw; }
        if (f[2]=='6') {
          swr_={clock_().second,raw}; txReadback(swrBit);
          const std::array<double,5> x{12,39,65,89,242}, y{1,1.35,1.5,2,5};
          double swr=1;
          for (std::size_t i=1;i<x.size();++i) {
            if (raw>x[i-1]) swr=y[i-1]+(raw-x[i-1])*(y[i]-y[i-1])/(x[i]-x[i-1]);
            if (raw<=x[i]) break;
          }
          update.swr=swr;
        }
        if (f[2]=='5' && powerHead_.at>=0) {
          forward_={clock_().second,raw}; txReadback(forwardBit);
          if (powerHead_.value==1) update.forwardPowerWatts=raw*10.0/255;
          else {
            const std::array<double,7> x{0,10,50,100,150,200,250}, y{0,.8,8,26,54,92,140};
            double watts=0;
            for (std::size_t i=1;i<x.size();++i) {
              if (raw>=x[i-1]) watts=y[i-1]+(raw-x[i-1])*(y[i]-y[i-1])/(x[i]-x[i-1]);
              if (raw<=x[i]) break;
            }
            update.forwardPowerWatts=watts;
          }
        }
        valid=true;
      }
    }
    // Query echoes, unknown frames and malformed answers do not establish readiness.
    if (valid) { lastCat_ = clock_().second; emit telemetryUpdated(update); maybeReady(); }
  }
}
void FTX1Session::receiveAudio(const std::vector<float>& samples, int rate, qint64 mono) {
  if (!active(state_)) return;
  if ((rate != 12000 && rate != 48000) || samples.empty() || samples.size() % 2) {
    fail("FTX-1 requires stereo PCM at 12 or 48 kHz"); return;
  }
  for (float s : samples) if (!std::isfinite(s)) { fail("Invalid USB PCM sample"); return; }
  const auto [utcNow, steadyNow] = clock_();
  const auto offset = utcNow - steadyNow;
  if (rate_ != rate || std::abs(offset - clockOffset_) > 100000000LL ||
      (expectedMono_ && std::abs(mono - expectedMono_) > 2000000LL)) {
    inputCount_ = 0; history_ = {}; streamEpoch_ = mono + offset;
    discontinuity_ = true; rate_ = rate; clockOffset_ = offset;
  }
  expectedMono_ = mono + static_cast<qint64>(samples.size()/2) * 1000000000LL / rate;
  lastAudio_ = steadyNow; lastAudioMono_=mono;
  if (txBusy()) { discontinuity_=true; return; }
  RadioPcmFrame frame; frame.sampleRate = 12000; frame.discontinuity = discontinuity_;
  bool first = true;
  for (std::size_t i = 0; i < samples.size()/2; ++i, ++inputCount_) {
    std::array<float,2> output{};
    for (int ch = 0; ch < 2; ++ch) history_[ch][inputCount_ % 63] = samples[i*2+ch];
    if (rate == 48000) {
      if (inputCount_ < 64 || inputCount_ % 4) continue;
      for (int ch = 0; ch < 2; ++ch) for (int j = 0; j < 63; ++j)
        output[ch] += taps[j] * history_[ch][(inputCount_ - j) % 63];
    } else output = {samples[i*2], samples[i*2+1]};
    if (first) {
      frame.firstSampleEpochNanoseconds = streamEpoch_ +
        (static_cast<qint64>(inputCount_) - (rate == 48000 ? 31 : 0)) * 1000000000LL / rate;
      first = false;
    }
    frame.main.push_back(output[options_.mainChannel]);
    if (subEnabled_) frame.sub.push_back(output[options_.subChannel]);
  }
  if (frame.main.empty()) return;
  audioSeen_ = true; maybeReady();
  if (state_ == RadioConnectionState::ready) { discontinuity_ = false; emit receiveAudioFrame(frame); }
}
} // namespace shdigi::yaesu
