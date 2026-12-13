// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/core/RadioAdapter.hpp"
#include "shdigi/core/RadioWaveformTransport.hpp"
#include "shdigi/radios/RadioEventSource.hpp"
#include <QTimer>
#include <functional>
#include <memory>
#include <deque>
#include <array>

namespace shdigi::yaesu {
class FTX1Descriptor final : public IRadioAdapterDescriptor {
 public:
  std::string_view id() const noexcept override { return "yaesu.ftx1"; }
  std::string_view displayName() const noexcept override { return "Yaesu FTX-1"; }
  const RadioCapabilities& capabilities() const noexcept override;
  RadioRoutePlan buildRoutePlan(const RadioRouteSnapshot&, const TxRouteIntent&) const override;
  bool routeMatches(const RadioRouteSnapshot&, const TxRouteIntent&) const override;
  RadioControlPlan tuneReceiver(std::string_view receiver, std::uint64_t hz,
                                bool selectDataMode = true) const override;
};
const FTX1Descriptor& ftx1Descriptor();

// Injectable endpoints own resources; close must stop all callbacks before returning.
class FTX1Endpoints : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
  virtual bool open(const RadioConnectionOptions&, QString& error) = 0;
  virtual bool writeCat(const QByteArray&) = 0;
  virtual void close() = 0;
  virtual bool outputAvailable() const { return false; }
  virtual bool beginOutput(QString&) { return false; }
  // Mono 12 kHz float source frames. Native conversion/queueing stays here.
  virtual qint64 outputCapacityFrames() const { return 0; }
  virtual qint64 outputQueuedFrames() const { return 0; }
  virtual bool outputUnderrun() const { return false; }
  // How far ahead of real time (12 kHz frames) transmit audio is queued.
  // Desktop: 480 (40 ms). iPadOS needs more: its main thread can stall ~30 ms.
  // Halting discards the queue, so depth does not delay unkeying.
  virtual qint64 outputLeadFrames() const { return 480; }
  virtual bool writeOutput(std::span<const float>) { return false; }
  virtual void stopOutput() {}
  // Bounded emergency unkey/readback before closing the CAT port.
  virtual bool forceReceive() { return false; }
 signals:
  void catBytes(const QByteArray& bytes);
  // Stereo float PCM, 12 or 48 kHz. Timestamp uses std::chrono::steady_clock.
  void audioBlock(const std::vector<float>& samples, int rate, qint64 firstSampleMonotonicNs);
  void endpointError(const QString& error);
};
std::unique_ptr<FTX1Endpoints> createFTX1UsbEndpoints();

class FTX1Session final : public RadioEventSource, public IRadioControl, public IRadioWaveformTransport,
                          public IRadioCwKeyer {
  Q_OBJECT
 public:
  // Returns {UTC ns, steady-clock ns}; injectable for clock-jump tests.
  using Clock = std::function<std::pair<qint64, qint64>()>;
  explicit FTX1Session(std::unique_ptr<FTX1Endpoints> endpoints = createFTX1UsbEndpoints(), Clock clock = {});
  ~FTX1Session() override;
  RadioConnectionState connectionState() const noexcept override { return state_; }
  bool connectRadio(const RadioConnectionOptions&) override;
  void connectNetwork(std::string_view, std::uint16_t, std::string_view) override;
  void disconnect() override;
  bool setSecondaryReceiverEnabled(bool enabled) override;
  bool sendGuardedControl(std::string_view command) override;
  bool prepareTransmitEnvironment(TransmitEnvironment) override { return false; }
  bool startTransmitWaveform(std::span<const float>, std::uint32_t, double,
      const TxSafetySnapshot&, std::int64_t = 0, bool = false) override;
  bool waveformTransmitAvailable() const override;
  bool receiveRestored() const override { return rxRestored_; }
  void haltTransmitWaveform() override;
  bool setTransmitAudioGain(double) override;
  void refreshTransmitClockHealth(bool) override;
  WaveformTransmitState transmitState() const override { return txState_; }
  std::string transmitError() const override { return txError_; }
  std::string transmitReadiness(const TxSafetySnapshot&) const override;
  std::int64_t preparationLeadNanoseconds() const override { return 1500000000LL; }
  // Fake-it split: FT audio always goes to the radio at 1500 Hz (the DATA
  // SHIFT centre). VFO A/B moves by (TX offset - 1500) for the transmission
  // and is restored before receive is reported.
  static constexpr std::uint32_t kFakeItAudioHz = 1500;
  std::uint32_t fakeItAudioFrequencyHz() const override { return kFakeItAudioHz; }
  // CW through keyer memory 5 (the FTX-1 has no free-text keying command):
  // "KM5text;" writes up to 50 characters, "KY05;" plays them, "KY00;" stops.
  CwKeyerDialect cwDialect() const noexcept override { return CwKeyerDialect::yaesuMemory; }
  bool cwKeyerReady() const override;
  bool sendCwText(std::string_view encoded) override;
  bool stopCw() override;
  bool setCwSpeed(int wpm) override;
  bool selectCwMode() override;
  static constexpr int kCwMemory = 5;
  // Also driven by the precise Qt timer; fake clocks can advance without sleeps.
  void serviceTransmit();
  void serviceCat();
 private:
  void state(RadioConnectionState);
  void fail(const QString&);
  void receiveCat(const QByteArray&);
  void receiveAudio(const std::vector<float>&, int, qint64);
  void maybeReady();
  void poll();
  enum TxField : unsigned { vfoBit=1, frequencyBit=2, modeBit=4, usbBit=8, shiftBit=16, pttBit=32, alcBit=64, swrBit=128, powerBit=256, forwardBit=512 };
  bool txBusy() const;
  void stopTransmit(std::string reason = {});
  void txQueryWritten(const QByteArray&);
  void txReadback(unsigned bit);
  bool txRouteMatches() const;
  QByteArray dialCommand(std::uint64_t hz) const;
  bool feedbackFresh(qint64 now) const;
  bool txWrite(const QByteArray& command);
  void resetTransmit();
  struct Reading { qint64 at{-1}; int value{}; };
  std::array<qint64,2> frequencyAt_{{-1,-1}}, modeAt_{{-1,-1}};
  std::array<std::uint64_t,2> frequencies_{};
  std::array<int,2> modes_{{-1,-1}};
  Reading txVfo_, ptt_, usbInput_, dataShift_, alc_, swr_, powerHead_, forward_;
  qint64 powerAt_{-1};
  QTimer txTimer_;
  WaveformTransmitState txState_{WaveformTransmitState::idle};
  TxSafetySnapshot txRequirements_;
  std::vector<float> txSamples_;
  std::string txError_;
  std::size_t txCursor_{}, txFirstCursor_{};
  double txGain_{1};
  unsigned txQueried_{}, txConfirmed_{};
  int savedTxVfo_{}, savedMode_{}, txReceiver_{};
  std::uint64_t txDialHz_{}; // dial while keyed; differs from the route dial under fake-it
  bool fakeShift_{};
  qint64 txDeadline_{}, txEpoch_{}, txClockOffset_{}, txLastTick_{}, txClockHealthAt_{},
    txStreamStarted_{}, txDrainDeadline_{}, txRestoreAt_{}, txNextUnkey_{}, lastAudioMono_{};
  bool txPartial_{}, txClockHealthy_{true}, rxRestored_{true}, keyMayBeActive_{},
    restoringRoute_{}, awaitingRxAudio_{}, outputWritten_{}, disconnecting_{}, shutdownUnconfirmed_{};
  std::unique_ptr<FTX1Endpoints> endpoints_;
  Clock clock_;
  RadioConnectionState state_{RadioConnectionState::disconnected};
  RadioConnectionOptions options_;
  QTimer commandTimer_, deadline_, watchdog_;
  std::deque<QByteArray> commands_;
  QByteArray incoming_;
  bool discarding_{false}, subEnabled_{true}, audioSeen_{false};
  unsigned readbacks_{};
  unsigned pollCycles_{};
  qint64 lastCat_{}, lastAudio_{}, clockOffset_{}, expectedMono_{}, streamEpoch_{};
  int rate_{};
  std::uint64_t inputCount_{};
  std::array<std::array<float, 63>, 2> history_{};
  bool discontinuity_{true};
};
} // namespace shdigi::yaesu
