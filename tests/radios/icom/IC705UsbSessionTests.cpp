// SPDX-License-Identifier: GPL-3.0-or-later
// IC-705 over USB against a fake radio behind fake USB endpoints: CI-V
// queries are answered a millisecond later, and USB audio arrives every 20 ms.
#include "shdigi/radios/icom/IC705UsbSession.hpp"
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include "shdigi/radios/icom/IcomCivCodec.hpp"
#include "shdigi/radios/icom/IcomTxReadback.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <chrono>

using namespace shdigi;
using namespace shdigi::icom;

namespace {
qint64 steadyNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}

class FakeIc705Usb final : public usb::UsbRadioEndpoints {
 public:
  // Radio state.
  std::uint64_t frequencyHz{14'074'000};
  std::uint8_t mode{1}, dataMode{1}, dataInput{dataInputUsb};
  bool transmitting{}, split{}, answerCiv{true}, sendAudio{true};
  int keyCount{}, unkeyCount{}, forceReceiveCount{};
  bool forceReceiveResult{true};
  // Output side.
  std::vector<float> sent;
  qint64 firstWriteNs{};
  bool outputOpen{};

  bool open(const RadioConnectionOptions& options, QString& error) override {
    if (options.serialPort == "missing") { error = "USB driver port missing not found"; return false; }
    opened = true;
    audio.setInterval(20);
    audioOrigin = steadyNs(); audioFrames = 0;
    QObject::connect(&audio, &QTimer::timeout, this, [this] {
      if (!sendAudio) return;
      // 20 ms of 48 kHz stereo: a 1 kHz tone on the left, silence on the right.
      std::vector<float> block(960 * 2);
      for (std::size_t i = 0; i < 960; ++i) block[i * 2] = 0.1F * std::sin(phase += 2 * 3.14159265 * 1000 / 48000);
      // Timestamps count samples from one origin, as the real endpoints do.
      emit audioBlock(block, 48000, audioOrigin + audioFrames * 1'000'000'000 / 48000);
      audioFrames += 960;
    });
    audio.start();
    return true;
  }
  bool writeCat(const QByteArray& bytes) override {
    if (!opened) return false;
    codec.append(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                           static_cast<std::size_t>(bytes.size())));
    while (const auto frame = codec.takeFrame()) answer(*frame);
    return true;
  }
  void close() override { opened = false; audio.stop(); stopOutput(); }
  bool outputAvailable() const override { return opened; }
  bool beginOutput(QString&) override { outputOpen = true; sent.clear(); firstWriteNs = 0; return true; }
  qint64 outputCapacityFrames() const override { return outputOpen ? 12000 : 0; }
  qint64 outputQueuedFrames() const override {
    if (!outputOpen || !firstWriteNs) return 0;
    const auto played = (steadyNs() - firstWriteNs) * 12000 / 1'000'000'000;
    return std::max<qint64>(0, static_cast<qint64>(sent.size()) - played);
  }
  bool writeOutput(std::span<const float> samples) override {
    if (!outputOpen) return false;
    if (!firstWriteNs) firstWriteNs = steadyNs();
    sent.insert(sent.end(), samples.begin(), samples.end());
    return true;
  }
  void stopOutput() override { outputOpen = false; }
  bool forceReceive() override {
    ++forceReceiveCount;
    if (forceReceiveResult) transmitting = false;
    return forceReceiveResult;
  }

 private:
  void reply(std::uint8_t command, const Bytes& data) {
    if (!answerCiv) return;
    const auto frame = CivCodec::buildFrame(controllerAddress, command, data);
    // CivCodec::buildFrame addresses the frame from the controller; answer as the radio.
    Bytes answer = frame;
    answer[2] = controllerAddress; answer[3] = ic705Address;
    QTimer::singleShot(1, this, [this, answer] {
      if (opened) emit catBytes(QByteArray(reinterpret_cast<const char*>(answer.data()),
                                           static_cast<qsizetype>(answer.size())));
    });
  }
  void ok() { reply(0xfb, {}); }
  void answer(const CivFrame& f) {
    if (f.destination != ic705Address || f.source != controllerAddress) return;
    const auto& d = f.data;
    switch (f.command) {
      case 0x03: reply(0x03, CivCodec::encodeFrequency(frequencyHz)); break;
      case 0x04: reply(0x04, Bytes{mode, 1}); break;
      case 0x05:
        if (const auto hz = CivCodec::decodeFrequency(d)) frequencyHz = *hz;
        ok(); break;
      case 0x06: if (!d.empty()) mode = d[0]; ok(); break;
      case 0x0f: reply(0x0f, Bytes{static_cast<std::uint8_t>(split)}); break;
      case 0x14:
        if (d.size() == 1 && d[0] == 0x0a) reply(0x14, Bytes{0x0a, 0x01, 0x28});
        else if (d.size() == 1 && d[0] == 0x09) reply(0x14, Bytes{0x09, 0x01, 0x28});
        else ok();
        break;
      case 0x15:
        if (d.size() == 1 && d[0] == 0x02) reply(0x15, Bytes{0x02, 0x00, 0x90});
        else if (d.size() == 1) reply(0x15, Bytes{d[0], 0x00, 0x00});
        break;
      case 0x1a:
        if (d == Bytes{0x06}) reply(0x1a, Bytes{0x06, dataMode, 1});
        else if (d == Bytes{0x05, 0x01, 0x19}) reply(0x1a, Bytes{0x05, 0x01, 0x19, dataInput});
        else if (d.size() == 3 && d[0] == 0x05 && d[1] == 0x00) reply(0x1a, Bytes{0x05, 0x00, d[2], 0x00});
        else ok();
        break;
      case 0x1c:
        if (d == Bytes{0x00}) reply(0x1c, Bytes{0x00, static_cast<std::uint8_t>(transmitting)});
        else if (d.size() == 2 && d[0] == 0) {
          transmitting = d[1] == 1;
          (transmitting ? keyCount : unkeyCount)++;
          ok();
        }
        break;
      default: ok(); break;
    }
  }
  CivCodec codec;
  QTimer audio;
  qint64 audioOrigin{}, audioFrames{};
  double phase{};
  bool opened{};
};

struct Harness {
  FakeIc705Usb* radio{};
  std::unique_ptr<RadioEventSource> session;
  IRadioControl* control{};
  IC705WaveformTransport* tx{};
  IC705TxPreflightSource* source{};
  TxSafetySnapshot requirements{.clockHealthy = true, .payloadReady = true,
      .route = {.radio = "icom.ic705", .receiver = "main", .vfoOrSlice = "A",
          .dialFrequencyHz = 14'074'000, .audioFrequencyHz = 1500}};
  RadioConnectionOptions options{.pathId = "usb-audio-cat", .serialPort = "IC705Serial1",
      .baudRate = 115200, .audioInputId = "in", .audioOutputId = "out"};
  Harness() {
    auto endpoints = std::make_unique<FakeIc705Usb>();
    radio = endpoints.get();
    session = createIC705UsbSession(std::move(endpoints));
    control = dynamic_cast<IRadioControl*>(session.get());
    tx = dynamic_cast<IC705WaveformTransport*>(session.get());
    source = dynamic_cast<IC705TxPreflightSource*>(session.get());
  }
  bool connect() { return control->connectRadio(options); }
  bool txReady() const {
    const auto o = source->transmitObservation(requirements);
    return o.safety.routeConfirmed && o.feedbackFresh && o.networkInputConfirmed;
  }
  bool start(std::size_t samples, std::int64_t epoch = 0) {
    return tx->startTransmitWaveform(std::vector<float>(samples, 0.25F), 12000, 0.5, requirements, epoch);
  }
  // A slot 400 ms ahead. PTT comes up about 150 ms after start, so a slot due
  // now has already expired (100 ms limit) and is unkeyed within milliseconds,
  // which a 50 ms QTRY poll can miss.
  bool startNextSlot(std::size_t samples) {
    return start(samples, QDateTime::currentMSecsSinceEpoch() * 1'000'000 + 400'000'000);
  }
};
}  // namespace

class IC705UsbSessionTests : public QObject {
  Q_OBJECT
 private slots:
  void initTestCase() { qRegisterMetaType<RadioTelemetryUpdate>(); qRegisterMetaType<RadioPcmFrame>(); }

  void rejectsIncompleteOptions() {
    Harness h;
    auto options = h.options;
    options.pathId = "network";
    QVERIFY(!h.control->connectRadio(options));
    options = h.options; options.serialPort.clear();
    QVERIFY(!h.control->connectRadio(options));
    options = h.options; options.baudRate = 1200;
    QVERIFY(!h.control->connectRadio(options));
    QCOMPARE(h.control->connectionState(), RadioConnectionState::disconnected);
  }

  void openFailureReportsError() {
    Harness h;
    QSignalSpy failures(h.session.get(), &RadioEventSource::failure);
    auto options = h.options; options.serialPort = "missing";
    QVERIFY(!h.control->connectRadio(options));
    QCOMPARE(h.control->connectionState(), RadioConnectionState::error);
    QVERIFY(failures.last().first().toString().contains("not found"));
  }

  void connectsAndPublishesReceive() {
    Harness h;
    QSignalSpy connected(h.session.get(), &RadioEventSource::connected);
    QSignalSpy telemetry(h.session.get(), &RadioEventSource::telemetryUpdated);
    QSignalSpy audio(h.session.get(), &RadioEventSource::receiveAudioFrame);
    QVERIFY(h.connect());
    QTRY_COMPARE_WITH_TIMEOUT(connected.size(), 1, 3000);
    QCOMPARE(h.control->connectionState(), RadioConnectionState::ready);
    QTest::qWait(500);  // CI-V goes one frame at a time; let the first poll finish
    bool sawFrequency = false, sawDataMode = false;
    for (const auto& args : telemetry) {
      const auto update = args.first().value<RadioTelemetryUpdate>();
      if (update.mainFrequencyHz == std::optional<std::uint64_t>{14'074'000}) sawFrequency = true;
      if (update.mainMode == std::optional<int>{6}) sawDataMode = true;
    }
    QVERIFY(sawFrequency);
    QVERIFY(sawDataMode);
    QTRY_VERIFY_WITH_TIMEOUT(audio.size() >= 3, 2000);
    const auto frame = audio.last().first().value<RadioPcmFrame>();
    QCOMPARE(frame.sampleRate, 12000);
    QCOMPARE(frame.main.size(), std::size_t{240});  // 20 ms at 12 kHz after the 48 kHz decimation
    QVERIFY(frame.sub.empty());
    QVERIFY(h.tx->waveformTransmitAvailable());
  }

  void noCivReplyTimesOut() {
    Harness h;
    h.radio->answerCiv = false;
    QSignalSpy failures(h.session.get(), &RadioEventSource::failure);
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(!failures.isEmpty(), 7000);
    QVERIFY(failures.last().first().toString().contains("No CI-V reply"));
    QCOMPARE(h.control->connectionState(), RadioConnectionState::error);
  }

  void transmitsWaveformAndRestoresReceive() {
    Harness h;
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready && h.txReady(), 3000);
    QVERIFY(h.tx->transmitReadiness(h.requirements).empty());
    // A slot 400 ms ahead, so PTT is confirmed before the audio is due.
    QVERIFY(h.start(12'000, QDateTime::currentMSecsSinceEpoch() * 1'000'000 + 400'000'000));  // 1 s
    QTRY_VERIFY_WITH_TIMEOUT(h.radio->transmitting, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(h.tx->transmitState(), WaveformTransmitState::complete, 5000);
    QVERIFY2(h.tx->transmitError().empty(), h.tx->transmitError().c_str());
    QVERIFY(!h.radio->transmitting);
    QCOMPARE(h.radio->keyCount, 1);
    QVERIFY(h.radio->unkeyCount >= 1);
    // The waveform went out at the requested gain. Audio starts on the first
    // 5 ms service tick after the slot; samples before it are skipped to stay aligned.
    QVERIFY2(h.radio->sent.size() > 11'700 && h.radio->sent.size() <= 12'000,
             QByteArray::number(static_cast<qulonglong>(h.radio->sent.size())).constData());
    QCOMPARE(h.radio->sent.front(), 0.125F);
    QVERIFY(h.tx->receiveRestored());
    QCOMPARE(h.control->connectionState(), RadioConnectionState::ready);
  }

  void refusesWithoutUsbDataInput() {
    Harness h;
    h.radio->dataInput = dataInputWlan;
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(QString::fromStdString(h.tx->transmitReadiness(h.requirements)).contains("DATA MOD to USB (now WLAN)"), 2000);
    QVERIFY(!h.start(12'000));
    QCOMPARE(h.radio->keyCount, 0);
  }

  void haltUnkeysAndRestores() {
    Harness h;
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready && h.txReady(), 3000);
    // CI-V goes one frame at a time, so route checks take a while: slot 400 ms ahead.
    QVERIFY(h.start(60'000, QDateTime::currentMSecsSinceEpoch() * 1'000'000 + 400'000'000));  // 5 s
    QTRY_VERIFY_WITH_TIMEOUT(h.tx->transmitState() == WaveformTransmitState::streaming && !h.radio->sent.empty(), 2000);
    h.tx->haltTransmitWaveform();
    QTRY_COMPARE_WITH_TIMEOUT(h.tx->transmitState(), WaveformTransmitState::complete, 2000);
    QVERIFY(!h.radio->transmitting);
    QVERIFY(h.radio->sent.size() < 60'000);
    QVERIFY(h.tx->receiveRestored());
  }

  void disconnectWhileKeyedUsesEmergencyUnkey() {
    Harness h;
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready && h.txReady(), 3000);
    QVERIFY(h.startNextSlot(60'000));
    QTRY_VERIFY_WITH_TIMEOUT(h.radio->transmitting, 2000);
    h.control->disconnect();
    QCOMPARE(h.radio->forceReceiveCount, 1);
    QVERIFY(!h.radio->transmitting);
    QCOMPARE(h.control->connectionState(), RadioConnectionState::disconnected);
    // The unkey was confirmed, so the next connection may transmit again.
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready && h.txReady(), 3000);
    QVERIFY(h.tx->receiveRestored());
    QVERIFY(h.start(12'000));
    h.tx->haltTransmitWaveform();
    QTRY_COMPARE_WITH_TIMEOUT(h.tx->transmitState(), WaveformTransmitState::complete, 2000);
  }

  void unconfirmedEmergencyUnkeyBlocksTransmit() {
    Harness h;
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready && h.txReady(), 3000);
    QVERIFY(h.startNextSlot(60'000));
    QTRY_VERIFY_WITH_TIMEOUT(h.radio->transmitting, 2000);
    h.radio->forceReceiveResult = false;
    h.control->disconnect();
    QCOMPARE(h.radio->forceReceiveCount, 1);
    QVERIFY(h.radio->transmitting);  // the radio never confirmed receive
    // Reconnecting unkeys it first; TX is allowed again once the radio reads back receive.
    QVERIFY(h.connect());
    QVERIFY(!h.tx->receiveRestored());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!h.radio->transmitting && h.tx->receiveRestored(), 2000);
  }

  // Receive only, against a real IC-705 on USB. Skipped unless
  // SHDIGI_IC705_USB_PORT names its CI-V port (e.g. /dev/cu.usbmodem212201);
  // SHDIGI_IC705_USB_AUDIO picks the input by name (default "USB Audio CODEC").
  void hardwareReceive() {
    const auto port = qEnvironmentVariable("SHDIGI_IC705_USB_PORT");
    if (port.isEmpty()) QSKIP("Set SHDIGI_IC705_USB_PORT to test a real IC-705");
    const auto audioName = qEnvironmentVariable("SHDIGI_IC705_USB_AUDIO", "USB Audio CODEC");
    QString inputId;
    for (const auto& device : QMediaDevices::audioInputs()) {
      qInfo().noquote() << "audio input:" << device.description();
      if (inputId.isEmpty() && device.description().contains(audioName))
        inputId = QString::fromLatin1(device.id().toBase64());
    }
    QVERIFY2(!inputId.isEmpty(), "no matching USB audio input");
    auto session = createIC705UsbSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy connected(session.get(), &RadioEventSource::connected);
    QSignalSpy telemetry(session.get(), &RadioEventSource::telemetryUpdated);
    QSignalSpy audio(session.get(), &RadioEventSource::receiveAudioFrame);
    QSignalSpy scope(session.get(), &RadioEventSource::panadapterFrame);
    QSignalSpy failures(session.get(), &RadioEventSource::failure);
    QVERIFY(control->connectRadio({.pathId = "usb-audio-cat", .serialPort = port.toStdString(),
                                   .baudRate = 115200, .audioInputId = inputId.toStdString()}));
    QTRY_VERIFY_WITH_TIMEOUT(!connected.isEmpty() || !failures.isEmpty(), 8000);
    QVERIFY2(failures.isEmpty(), failures.isEmpty() ? "" : qPrintable(failures.first().first().toString()));
    QTest::qWait(4000);
    std::optional<std::uint64_t> hz; std::optional<int> mode; std::optional<double> sMeter; std::optional<bool> input;
    for (const auto& args : telemetry) {
      const auto u = args.first().value<RadioTelemetryUpdate>();
      if (u.mainFrequencyHz) hz = u.mainFrequencyHz;
      if (u.mainMode) mode = u.mainMode;
      if (u.mainSignalDbAboveS9) sMeter = u.mainSignalDbAboveS9;
      if (u.dataModeNetworkInput) input = u.dataModeNetworkInput;
    }
    std::size_t samples = 0; int gaps = 0; float peak = 0;
    for (const auto& args : audio) {
      const auto f = args.first().value<RadioPcmFrame>();
      samples += f.main.size(); gaps += f.discontinuity;
      for (float v : f.main) peak = std::max(peak, std::abs(v));
    }
    qInfo().noquote() << QStringLiteral("dial %1 Hz · mode %2 · S %3 dB over S9 · DATA MOD USB %4 · "
                                        "%5 audio frames, %6 samples, %7 discontinuities, peak %8 · %9 scope frames")
        .arg(hz.value_or(0)).arg(mode.value_or(-1)).arg(sMeter.value_or(-999)).arg(input.value_or(false))
        .arg(audio.size()).arg(samples).arg(gaps).arg(peak).arg(scope.size());
    QVERIFY(hz && *hz > 0);
    QVERIFY(mode.has_value());
    // About 12 kHz of audio over the 4 s window.
    QVERIFY2(samples > 40'000, qPrintable(QString::number(samples)));
    control->disconnect();
  }

  void guardedTuningOnlyWhileReceiving() {
    Harness h;
    QVERIFY(h.connect());
    QTRY_VERIFY_WITH_TIMEOUT(h.control->connectionState() == RadioConnectionState::ready, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(h.txReady(), 3000);
    auto set = CivCodec::buildFrame(ic705Address, 0x05, CivCodec::encodeFrequency(7'074'000));
    QVERIFY(h.control->sendGuardedControl(std::string(set.begin(), set.end())));
    QTRY_COMPARE_WITH_TIMEOUT(h.radio->frequencyHz, std::uint64_t{7'074'000}, 1000);
    // Anything outside the tuning whitelist is refused (here: PTT on).
    const auto key = CivCodec::buildFrame(ic705Address, 0x1c, Bytes{0, 1});
    QVERIFY(!h.control->sendGuardedControl(std::string(key.begin(), key.end())));
    QVERIFY(!h.radio->transmitting);
  }
};

QTEST_GUILESS_MAIN(IC705UsbSessionTests)
#include "IC705UsbSessionTests.moc"
