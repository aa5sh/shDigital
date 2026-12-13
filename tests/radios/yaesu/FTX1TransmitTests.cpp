// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include <QTest>
#include "shdigi/radios/usb/UsbAudioPcm.hpp"
#include <cstring>
#include "FTX1TestEndpoints.hpp"
#include <algorithm>
#include <cmath>
using namespace shdigi;
using namespace shdigi::yaesu;
using shdigi::usb::encodeUsbOutputPcm;
namespace {
using shdigi::yaesu::testing::FakeUsb;
struct Rig {
  qint64 now{1000000000LL}, offset{299000000000LL};
  FakeUsb* usb{};
  std::unique_ptr<FTX1Session> session;
  RadioConnectionOptions options{.pathId="usb-audio-cat",.serialPort="fake",.audioInputId="input",.audioOutputId="output"};
  TxSafetySnapshot requirements{.connected=true,.clockHealthy=true,.payloadReady=true,
    .route={.radio="yaesu.ftx1",.receiver="main",.vfoOrSlice="A",.dialFrequencyHz=14074000,.audioFrequencyHz=1500}};
  Rig() {
    auto endpoint=std::make_unique<FakeUsb>(); usb=endpoint.get(); usb->now=&now;
    session=std::make_unique<FTX1Session>(std::move(endpoint),[this] { return std::pair<qint64,qint64>{now+offset,now}; });
    if (!session->connectRadio(options)) qFatal("fake connect failed");
    usb->reply("FA014074000;FB144174000;MD02;MD1C;FT0;TX0;EX0104131;EX0104181500;PC1005;RM4000000;RM6012000;RM5000000;");
    emit usb->audioBlock(std::vector<float>(480),12000,now);
  }
  qint64 utc() const { return now+offset; }
  void step(int milliseconds=5,bool health=true,bool audio=true) {
    for (int i=0;i<milliseconds/5;++i) {
      now+=5000000;
      if (health) session->refreshTransmitClockHealth(true);
      if ((now/5000000)%11==0) session->serviceCat();
      if (audio && (now/5000000)%4==0) emit usb->audioBlock(std::vector<float>(480),12000,now-20000000);
      session->serviceTransmit();
    }
  }
  bool start(qint64 epoch=0,bool partial=false,std::span<const float> samples={}) {
    static const std::vector<float> waveform(24000,.25f);
    return session->startTransmitWaveform(samples.empty() ? std::span<const float>(waveform) : samples,
      12000,.5,requirements,epoch ? epoch : utc()+1500000000LL,partial);
  }
};
}
class FTX1TransmitTests : public QObject {
  Q_OBJECT
 private slots:
  void nativeOutputFormats() {
    QAudioFormat format; format.setSampleRate(48000); format.setChannelCount(2); format.setSampleFormat(QAudioFormat::Float);
    float previous=0;
    const auto encoded=encodeUsbOutputPcm(std::vector<float>{.25f,.5f},format,1,previous);
    QCOMPARE(encoded.size(),64);
    for (int i=0;i<8;++i) {
      float silent=1,value=0; std::memcpy(&silent,encoded.constData()+i*8,4); std::memcpy(&value,encoded.constData()+i*8+4,4);
      QCOMPARE(silent,0.0f); QCOMPARE(value,(i+1)*.0625f);
    }
    const auto next=encodeUsbOutputPcm(std::vector<float>{.5f},format,1,previous);
    float continued=0; std::memcpy(&continued,next.constData()+4,4); QCOMPARE(continued,.5f);
    format.setSampleRate(12000); format.setChannelCount(1); format.setSampleFormat(QAudioFormat::Int16);
    const auto ints=encodeUsbOutputPcm(std::vector<float>{1,-1,.5f},format,0,previous);
    qint16 values[3]{}; std::memcpy(values,ints.constData(),6);
    QCOMPARE(values[0],qint16(32767)); QCOMPARE(values[1],qint16(-32767)); QCOMPARE(values[2],qint16(16383));
    QVERIFY(encodeUsbOutputPcm(std::vector<float>{.5f},format,1,previous).isEmpty());
    format.setSampleRate(44100); QVERIFY(encodeUsbOutputPcm(std::vector<float>{.5f},format,0,previous).isEmpty());
    // kAllChannels puts the same audio on both channels (IC-705 USB TX).
    format.setSampleRate(12000); format.setChannelCount(2); previous=0;
    const auto both=encodeUsbOutputPcm(std::vector<float>{.5f},format,shdigi::usb::kAllChannels,previous);
    qint16 pair[2]{}; std::memcpy(pair,both.constData(),4);
    QCOMPARE(pair[0],qint16(16383)); QCOMPARE(pair[1],qint16(16383));
    QVERIFY(encodeUsbOutputPcm(std::vector<float>{.5f},format,-2,previous).isEmpty());
  }
  void scheduledAndRestore() {
    Rig r;
    QCOMPARE(r.session->connectionState(),RadioConnectionState::ready);
    QVERIFY(r.session->waveformTransmitAvailable());
    QVERIFY(r.session->transmitReadiness(r.requirements).empty());
    const auto epoch=r.utc()+1500000000LL;
    QVERIFY(r.start(epoch));
    QCOMPARE(r.usb->keys,0); QVERIFY(!r.session->receiveRestored());
    r.step(1400); QVERIFY(r.usb->received.empty());
    r.step(3100);
    QCOMPARE(r.session->transmitState(),WaveformTransmitState::complete);
    QVERIFY(r.session->receiveRestored()); QVERIFY(!r.usb->ptt);
    QCOMPARE(r.usb->mode[0],2); QCOMPARE(r.usb->vfo,0);
    QCOMPARE(r.usb->received.size(),std::size_t(24000));
    QCOMPARE(r.usb->received[500],.125f);
    QVERIFY(std::abs(r.usb->firstWrite+r.offset-epoch)<=5000000LL);
    QVERIFY(r.usb->keys==1 && r.usb->unkeys>=1);
    for (const auto& cmd:r.usb->commands) QVERIFY(!cmd.startsWith("PC") || cmd=="PC;");
  }
  void fakeItShiftsDialAndRestores() {
    Rig r;
    r.requirements.route.audioFrequencyHz=1100; r.requirements.waveformAudioFrequencyHz=1500;
    std::vector<std::uint64_t> reported;
    QObject::connect(r.session.get(),&FTX1Session::telemetryUpdated,[&](const RadioTelemetryUpdate& u) {
      if (u.mainFrequencyHz) reported.push_back(*u.mainFrequencyHz);
    });
    QVERIFY(r.start());
    std::uint64_t keyedDial=0;
    for (int i=0;i<900 && r.session->transmitState()!=WaveformTransmitState::complete;++i) {
      r.step(); if (r.usb->ptt) keyedDial=r.usb->frequency[0];
    }
    QCOMPARE(r.session->transmitState(),WaveformTransmitState::complete);
    // RF = 14,073,600 + 1500 = 14,074,000 + 1100.
    QCOMPARE(keyedDial,std::uint64_t(14073600));
    QCOMPARE(r.usb->frequencyChangesWhileKeyed,0);
    QCOMPARE(r.usb->frequency[0],std::uint64_t(14074000));
    QVERIFY(r.session->receiveRestored()); QVERIFY(!r.usb->ptt);
    const auto shiftAt=r.usb->commands.indexOf("FA014073600;"), keyAt=r.usb->commands.indexOf("TX1;");
    const auto restoreAt=r.usb->commands.indexOf("FA014074000;");
    QVERIFY(shiftAt>=0 && keyAt>shiftAt && restoreAt>keyAt);
    // The app never sees the shifted dial, so it does not treat TX as a retune.
    QVERIFY(std::find(reported.begin(),reported.end(),std::uint64_t(14073600))==reported.end());
  }
  void fakeItHaltRestoresDial() {
    Rig r;
    r.requirements.route.audioFrequencyHz=2400; r.requirements.waveformAudioFrequencyHz=1500;
    QVERIFY(r.start());
    for (int i=0;i<400 && r.session->transmitState()!=WaveformTransmitState::streaming;++i) r.step();
    QCOMPARE(r.usb->frequency[0],std::uint64_t(14074900));
    r.session->haltTransmitWaveform(); r.step(1500);
    QCOMPARE(r.session->transmitState(),WaveformTransmitState::complete);
    QCOMPARE(r.usb->frequency[0],std::uint64_t(14074000));
  }
  void txAudioAlwaysLeftChannel() {
    Rig r; QCOMPARE(r.usb->openedOutputChannel,0);
    r.options.outputChannel=1;
    r.session->disconnect(); QVERIFY(r.session->connectRadio(r.options));
    QCOMPARE(r.usb->openedOutputChannel,0);
  }
  void fakeItRejectsBadAudio() {
    Rig r;
    r.requirements.waveformAudioFrequencyHz=100;
    QVERIFY(!r.start()); QVERIFY(!r.session->transmitError().empty());
    QVERIFY(r.usb->commands.indexOf("TX1;")<0);
  }
  void partialSlotTrimsAndLatency() {
    Rig r; r.options.outputLatencyMilliseconds=40;
    r.session->disconnect(); QVERIFY(r.session->connectRadio(r.options));
    r.usb->reply("FA014074000;FB144174000;MD02;MD1C;FT0;TX0;EX0104131;EX0104181500;PC1005;RM4000000;RM6012000;RM5000000;");
    emit r.usb->audioBlock(std::vector<float>(480),12000,r.now);
    std::vector<float> waveform(48000);
    for (std::size_t i=0;i<waveform.size();++i) waveform[i]=static_cast<float>(i)/100000;
    const auto epoch=r.utc()-500000000LL;
    QVERIFY(r.start(epoch,true,waveform)); r.step(5000);
    QVERIFY(!r.usb->received.empty());
    const auto skipped=(r.usb->firstWrite+r.offset+40000000LL-epoch)*12000/1000000000LL;
    QCOMPARE(r.usb->received.front(),waveform[skipped]*.5f);
    QCOMPARE(r.usb->received.size(),waveform.size()-skipped);
    QCOMPARE(r.session->transmitState(),WaveformTransmitState::complete);
  }
  void haltEveryPhase_data() {
    QTest::addColumn<int>("phase");
    QTest::newRow("preparing")<<0; QTest::newRow("keying")<<1; QTest::newRow("streaming")<<2;
  }
  void haltEveryPhase() {
    QFETCH(int,phase); Rig r; QVERIFY(r.start());
    for (int i=0;i<400;++i) {
      if ((phase==0 && r.session->transmitState()==WaveformTransmitState::confirmingRoute) ||
          (phase==1 && r.session->transmitState()==WaveformTransmitState::keying) ||
          (phase==2 && r.session->transmitState()==WaveformTransmitState::streaming)) break;
      r.step();
    }
    r.session->haltTransmitWaveform(); const auto sent=r.usb->received.size(); r.step(1500);
    QCOMPARE(r.usb->received.size(),sent);
    QVERIFY(r.session->receiveRestored()); QVERIFY(!r.usb->ptt); QCOMPARE(r.usb->mode[0],2);
    QCOMPARE(r.session->transmitState(),WaveformTransmitState::complete);
  }
  void failures_data() {
    QTest::addColumn<int>("failure");
    for (int i=0;i<11;++i) QTest::newRow(qPrintable(QString::number(i)))<<i;
  }
  void failures() {
    QFETCH(int,failure); Rig r; QVERIFY(r.start());
    if (failure==0) r.usb->silentQueries=true; // route deadline
    if (failure==1) { r.usb->echoSetters=true; r.usb->silentQueries=true; } // echoes aren't query answers
    if (failure==2) r.usb->refuseKey=true;
    if (failure==3) { r.offset+=500000000LL; }
    if (failure==4) r.usb->alc=64;
    if (failure==5) r.usb->swr=90;
    if (failure==6) r.usb->rejectWrite=true;
    if (failure==7) r.usb->noCapacity=true;
    if (failure==8) r.usb->wrongMode=true;
    if (failure==9) r.usb->dropPtt=true;
    if (failure==10) r.usb->underrun=true;
    r.step(5500);
    QVERIFY(!r.session->transmitError().empty()); QVERIFY(r.usb->flushes>0);
    QVERIFY(r.session->transmitState()==WaveformTransmitState::fault || r.session->connectionState()==RadioConnectionState::error);
    if (failure<=5 || failure==8 || failure==9) QVERIFY(r.usb->received.empty());
    QVERIFY(!r.usb->ptt);
  }
  void setterEchoCannotConfirmPtt() {
    Rig r; QVERIFY(r.start());
    for (int i=0;i<300 && r.session->transmitState()!=WaveformTransmitState::keying;++i) r.step();
    QCOMPARE(r.session->transmitState(),WaveformTransmitState::keying);
    r.usb->echoSetters=true; r.usb->dropPtt=true;
    r.step(3500);
    QCOMPARE(r.usb->keys,1); QVERIFY(r.usb->received.empty());
    QVERIFY(!r.session->receiveRestored());
    QVERIFY(r.session->transmitError().find("unconfirmed")!=std::string::npos);
  }
  void pacingGapStopsWithoutBacklog() {
    Rig r; QVERIFY(r.start()); r.step(1600);
    const auto sent=r.usb->received.size();
    r.now+=200000000LL; r.session->refreshTransmitClockHealth(true); r.session->serviceTransmit();
    QCOMPARE(r.usb->received.size(),sent);
    QVERIFY(r.session->transmitError().find("pacing")!=std::string::npos);
    r.step(1500); QVERIFY(r.session->receiveRestored());
  }
  void preflightAndPayload() {
    Rig r;
    r.usb->reply("EX0104130;"); QVERIFY(!r.start()); QCOMPARE(r.usb->keys,0);
    r.usb->reply("EX0104131;EX0104180000;"); QVERIFY(!r.start());
    QVERIFY(r.session->transmitError().find("1500 Hz")!=std::string::npos);
    r.usb->reply("EX0104181500;TX2;"); QVERIFY(!r.start());
    r.usb->reply("TX0;"); r.now+=3000000000LL; QVERIFY(!r.start());
    Rig valid;
    std::vector<float> invalid(1200,std::numeric_limits<float>::quiet_NaN()); QVERIFY(!valid.start(0,false,invalid));
    QVERIFY(!valid.session->startTransmitWaveform(std::vector<float>(1200),44100,1,valid.requirements));
    valid.usb->rejectOutput=true; QVERIFY(!valid.start()); QCOMPARE(valid.usb->keys,0);
  }
  void disconnectAndUnconfirmedUnkey() {
    Rig r; QVERIFY(r.start()); r.step(1600); QVERIFY(r.usb->ptt);
    r.session->disconnect(); QVERIFY(!r.usb->ptt); QVERIFY(r.usb->forceReceives>0); QVERIFY(!r.usb->opened);
    Rig stuck; QVERIFY(stuck.start()); stuck.step(1600); stuck.usb->refuseUnkey=true;
    stuck.session->haltTransmitWaveform(); stuck.step(2500);
    QCOMPARE(stuck.session->connectionState(),RadioConnectionState::error);
    QVERIFY(!stuck.session->receiveRestored()); QVERIFY(stuck.usb->ptt);
    QVERIFY(stuck.session->transmitError().find("unconfirmed")!=std::string::npos);
  }
  void lossOfAudioClockHealthAndRoute() {
    Rig r; QVERIFY(r.start()); r.step(1600);
    r.usb->frequency[0]=14075000; r.step(1800);
    QVERIFY(!r.session->transmitError().empty()); QVERIFY(!r.usb->ptt);
    Rig clock; QVERIFY(clock.start()); clock.step(1600); clock.step(1800,false);
    QVERIFY(clock.session->transmitError().find("clock")!=std::string::npos);
    Rig audio; QVERIFY(audio.start()); audio.step(1600); audio.session->haltTransmitWaveform(); audio.step(4500,true,false);
    QCOMPARE(audio.session->connectionState(),RadioConnectionState::error); QVERIFY(!audio.session->receiveRestored());
  }
};
QTEST_GUILESS_MAIN(FTX1TransmitTests)
#include "FTX1TransmitTests.moc"
