// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include "shdigi/radios/RadioAdapterRegistry.hpp"
#include "shdigi/decoder/K4DualDecodePipeline.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/ftx/WaveformGenerator.hpp"
#include <QTest>
#include <QSignalSpy>
#include <cmath>
#include <numbers>
using namespace shdigi;
using namespace shdigi::yaesu;
class FakeEndpoints final : public FTX1Endpoints {
 public:
  bool opened{}, failOpen{}, failWrite{};
  QList<QByteArray> writes;
  RadioConnectionOptions saved;
  bool open(const RadioConnectionOptions& options, QString& error) override {
    saved = options; opened = !failOpen; error = "fake missing device"; return opened;
  }
  bool writeCat(const QByteArray& bytes) override { if (failWrite) return false; writes.append(bytes); return opened; }
  void close() override { opened = false; }
  void cat(QByteArray bytes) { emit catBytes(bytes); }
  void pcm(std::vector<float> samples, int rate, qint64 first) { emit audioBlock(samples, rate, first); }
};
class FTX1SessionTests : public QObject {
  Q_OBJECT
  static RadioConnectionOptions options() {
    return {.pathId="usb-audio-cat", .serialPort="fake-enhanced", .baudRate=38400, .audioInputId="fake-input"};
  }
 private slots:
  void fragmentedControlAndReadiness() {
    auto endpoint = std::make_unique<FakeEndpoints>(); auto* fake = endpoint.get();
    FTX1Session session(std::move(endpoint), [] { return std::pair<qint64,qint64>{300000000000LL,1000000000LL}; });
    QSignalSpy ready(&session,&RadioEventSource::connected), telemetry(&session,&RadioEventSource::telemetryUpdated), frames(&session,&RadioEventSource::receiveAudioFrame);
    QVERIFY(session.connectRadio(options()));
    QCOMPARE(session.connectionState(),RadioConnectionState::initializing);
    fake->cat("FA;FB;MD0;MD1;TX;bad;FA014x74000;MD0G;");
    fake->cat(QByteArray(200,'x') + ";");
    QCOMPARE(telemetry.count(),0);
    fake->cat("FA0140"); fake->cat("74000;FB007047500;MD0C;MD1C;RM0123067;TX0;");
    QCOMPARE(telemetry.count(),6); QCOMPARE(ready.count(),0);
    auto update = qvariant_cast<RadioTelemetryUpdate>(telemetry.at(4).at(0));
    QCOMPARE(update.mainSignalLevel.value(),123); QCOMPARE(update.subSignalLevel.value(),67);
    QVERIFY(!update.forwardPowerWatts); QVERIFY(!update.alcLevel);
    fake->pcm({.25f,-.5f,.5f,-.25f},12000,1000000000LL);
    QCOMPARE(ready.count(),1); QCOMPARE(frames.count(),1);
    auto frame = qvariant_cast<RadioPcmFrame>(frames.at(0).at(0));
    QCOMPARE(frame.main[0],.25f); QCOMPARE(frame.sub[0],-.5f);
    QCOMPARE(frame.firstSampleEpochNanoseconds,300000000000LL); QVERIFY(frame.discontinuity);
    QVERIFY(!session.sendGuardedControl("TX1;")); QVERIFY(!session.sendGuardedControl("PC100;"));
    QVERIFY(!session.sendGuardedControl("FA014074000;TX1;"));
    QVERIFY(!session.prepareTransmitEnvironment(TransmitEnvironment::onAir));
    const auto plan = ftx1Descriptor().tuneReceiver("sub",7074000);
    QCOMPARE(plan.commands[0],std::string("FB007074000;"));
    QCOMPARE(plan.commands.size(),std::size_t(2));
    const auto keep = ftx1Descriptor().tuneReceiver("main",7030000,false);
    QCOMPARE(keep.commands,std::vector<std::string>{"FA007030000;"});
    QCOMPARE(keep.confirmationQueries,std::vector<std::string>{"FA;"});
    QVERIFY(session.sendGuardedControl(plan.commands[0]));
    QVERIFY(!ftx1Descriptor().buildRoutePlan({},{}).succeeded());
    QTRY_VERIFY_WITH_TIMEOUT(fake->writes.contains("FB007074000;"),1500);
    for (const auto& cmd : fake->writes) QVERIFY(!cmd.startsWith("TX1") && (!cmd.startsWith("PC") || cmd=="PC;"));
    session.disconnect(); fake->cat("FA014074000;"); fake->pcm({1,1},12000,1000000000LL);
    QCOMPARE(frames.count(),1); QVERIFY(!fake->opened);
  }
  void failuresAndReconnect() {
    auto endpoint = std::make_unique<FakeEndpoints>(); auto* fake = endpoint.get();
    FTX1Session session(std::move(endpoint));
    auto invalid = options(); invalid.pathId="network"; QVERIFY(!session.connectRadio(invalid));
    invalid=options(); invalid.audioInputId.clear(); QVERIFY(!session.connectRadio(invalid));
    invalid=options(); invalid.baudRate=230400; QVERIFY(!session.connectRadio(invalid));
    invalid=options(); invalid.subChannel=0; QVERIFY(!session.connectRadio(invalid));
    QVERIFY(!fake->opened);
    fake->failOpen=true; QVERIFY(!session.connectRadio(options())); QCOMPARE(session.connectionState(),RadioConnectionState::error);
    fake->failOpen=false; QVERIFY(session.connectRadio(options()));
    emit fake->endpointError("unplug"); QCOMPARE(session.connectionState(),RadioConnectionState::error); QVERIFY(!fake->opened);
    QVERIFY(session.connectRadio(options()));
    fake->cat("FA0140"); session.disconnect();
    QVERIFY(session.connectRadio(options())); fake->cat("74000;FB007074000;MD0C;MD1C;");
    fake->pcm({1,1},12000,1); QCOMPARE(session.connectionState(),RadioConnectionState::initializing);
    fake->cat("FA014074000;"); QCOMPARE(session.connectionState(),RadioConnectionState::ready);
    fake->failWrite=true; QTRY_COMPARE_WITH_TIMEOUT(session.connectionState(),RadioConnectionState::error,1000);
    QVERIFY(!fake->opened);
  }
  void deadlines() {
    auto endpoint = std::make_unique<FakeEndpoints>(); auto* fake = endpoint.get();
    qint64 mono=1000000000;
    FTX1Session session(std::move(endpoint),[&] { return std::pair<qint64,qint64>{mono+299000000000LL,mono}; });
    QVERIFY(session.connectRadio(options()));
    // Required initialization remains bounded even if polling writes succeed.
    QTRY_COMPARE_WITH_TIMEOUT(session.connectionState(),RadioConnectionState::error,4000);
    QVERIFY(session.connectRadio(options()));
    fake->cat("FA014074000;FB007074000;MD0C;MD1C;"); fake->pcm({1,1},12000,mono);
    QCOMPARE(session.connectionState(),RadioConnectionState::ready);
    mono+=4000000000LL;
    QTRY_COMPARE_WITH_TIMEOUT(session.connectionState(),RadioConnectionState::error,1000);
    QVERIFY(!fake->opened);
  }
  void decimationClockAndChannelContinuity() {
    auto endpoint = std::make_unique<FakeEndpoints>(); auto* fake = endpoint.get();
    qint64 offset=299000000000LL, mono=1000000000LL;
    FTX1Session session(std::move(endpoint),[&] { return std::pair<qint64,qint64>{mono+offset,mono}; });
    QSignalSpy frames(&session,&RadioEventSource::receiveAudioFrame);
    QVERIFY(session.connectRadio(options())); fake->cat("FA014074000;FB007074000;MD0C;MD1C;");
    for (int block=0;block<2;++block) {
      std::vector<float> pcm(4800*2);
      for (int i=0;i<4800;++i) { pcm[2*i]=.25f; pcm[2*i+1]=-.5f; }
      fake->pcm(pcm,48000,mono); mono+=100000000LL;
    }
    QCOMPARE(frames.count(),2);
    auto first=qvariant_cast<RadioPcmFrame>(frames[0][0]); auto second=qvariant_cast<RadioPcmFrame>(frames[1][0]);
    QCOMPARE(first.main.size(),std::size_t(1184)); QCOMPARE(second.main.size(),std::size_t(1200));
    QVERIFY(first.discontinuity); QVERIFY(!second.discontinuity);
    QVERIFY(std::abs(second.main[100]-.25f)<1e-5f); QVERIFY(std::abs(second.sub[100]+.5f)<1e-5f);
    QVERIFY(std::abs(second.firstSampleEpochNanoseconds-first.firstSampleEpochNanoseconds-
      static_cast<qint64>(first.main.size())*1000000000LL/12000)<2);
    offset+=500000000LL; fake->pcm(std::vector<float>(9600),48000,mono);
    QVERIFY(qvariant_cast<RadioPcmFrame>(frames.last()[0]).discontinuity);
    mono+=500000000LL; fake->pcm(std::vector<float>(9600),48000,mono);
    QVERIFY(qvariant_cast<RadioPcmFrame>(frames.last()[0]).discontinuity);
    QVERIFY(session.setSecondaryReceiverEnabled(false)); mono+=100000000LL;
    fake->pcm(std::vector<float>(9600),48000,mono);
    QVERIFY(qvariant_cast<RadioPcmFrame>(frames.last()[0]).sub.empty());
    fake->pcm({1,2,3},48000,mono); QCOMPARE(session.connectionState(),RadioConnectionState::error);
  }
  void registryPath() {
    RadioAdapterRegistry registry;
    QVERIFY(registry.registerAdapter(ftx1Descriptor(), [] { return std::make_unique<FTX1Session>(std::make_unique<FakeEndpoints>()); },"usb-audio-cat"));
    QVERIFY(registry.supportsPath("yaesu.ftx1","usb-audio-cat"));
    QVERIFY(!registry.createSession("yaesu.ftx1","network"));
    QVERIFY(registry.createSession("yaesu.ftx1","usb-audio-cat"));
    QVERIFY(ftx1Descriptor().capabilities().localRxAudio);
    QVERIFY(!ftx1Descriptor().capabilities().networkTxAudio);
  }
  void dualFt8Ft4Decode() {
    auto endpoint=std::make_unique<FakeEndpoints>(); auto* fake=endpoint.get();
    constexpr qint64 utc=300000000000LL, mono=1000000000LL;
    FTX1Session session(std::move(endpoint), [=] { return std::pair<qint64,qint64>{utc,mono}; });
    AsyncDecoder decoder(1,4);
    K4DualDecodePipeline pipeline(decoder,"ftx1.main","ftx1.sub",DigitalMode::ft8,DigitalMode::ft4);
    std::vector<std::future<DecodeBatch>> batches;
    connect(&session,&RadioEventSource::receiveAudioFrame,this,[&](const RadioPcmFrame& frame) {
      auto result=pipeline.ingest(frame);
      if(result.main.decode) batches.push_back(std::move(*result.main.decode));
      if(result.sub.decode) batches.push_back(std::move(*result.sub.decode));
    });
    QVERIFY(session.connectRadio(options())); fake->cat("FA014074000;FB007047500;MD0C;MD1C;");
    const auto mainEncoding=ftx::encodeMessage(DigitalMode::ft8,"CQ K1ABC FN42");
    const auto subEncoding=ftx::encodeMessage(DigitalMode::ft4,"CQ W9XYZ EN37");
    QVERIFY(mainEncoding.succeeded()); QVERIFY(subEncoding.succeeded());
    const auto main=ftx::generateWaveform(DigitalMode::ft8,mainEncoding.tones);
    const auto sub=ftx::generateWaveform(DigitalMode::ft4,subEncoding.tones);
    // Exercise the real 48 kHz conversion before shared FT8/FT4 decode.
    for(int block=0;block<150;++block) {
      std::vector<float> pcm(4800*2);
      for(int i=0;i<4800;++i) {
        const int index=block*1200+i/4-12000/2;
        if(index>=0 && index<static_cast<int>(main.samples.size())) pcm[2*i]=main.samples[index];
        if(index>=0 && index<static_cast<int>(sub.samples.size())) pcm[2*i+1]=sub.samples[index];
      }
      fake->pcm(pcm,48000,mono+block*100000000LL);
    }
    bool mainFound=false,subFound=false;
    for(auto& future:batches) {
      const auto batch=future.get(); QVERIFY(batch.succeeded());
      for(const auto& msg:batch.messages) {
        if(batch.receiver=="ftx1.main" && msg.text=="CQ K1ABC FN42") mainFound=true;
        if(batch.receiver=="ftx1.sub" && msg.text=="CQ W9XYZ EN37") subFound=true;
      }
    }
    QVERIFY(mainFound); QVERIFY(subFound);
    decoder.shutdown();
  }
};
QTEST_GUILESS_MAIN(FTX1SessionTests)
#include "FTX1SessionTests.moc"
