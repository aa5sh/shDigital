// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include <algorithm>
namespace shdigi::yaesu::testing {
class FakeUsb final : public FTX1Endpoints {
 public:
  qint64* now{};
  bool opened{}, available{true}, rejectOutput{}, rejectWrite{}, underrun{}, noCapacity{}, refuseUnkey{}, refuseKey{},
    silentQueries{}, echoSetters{}, dropPtt{}, wrongMode{}, latePtt{};
  int mode[2]{2,12}, vfo{}, keys{}, unkeys{}, flushes{}, forceReceives{};
  std::uint64_t frequency[2]{14074000,144174000};
  int frequencyChangesWhileKeyed{};
  int alc{}, swr{12};
  bool ptt{};
  qint64 firstWrite{-1}, sent{}, queueStart{-1};
  std::vector<float> received;
  QList<QByteArray> commands;
  int openedOutputChannel{-1};
  bool open(const RadioConnectionOptions& o, QString&) override { opened=true; openedOutputChannel=o.outputChannel; return true; }
  void close() override { opened=false; }
  bool outputAvailable() const override { return available; }
  bool beginOutput(QString& error) override { error="fake output busy"; firstWrite=queueStart=-1; sent=0; received.clear(); return !rejectOutput; }
  qint64 outputQueuedFrames() const override {
    return queueStart<0 ? 0 : std::max<qint64>(0,sent-(*now-queueStart)*12000/1000000000LL);
  }
  qint64 outputCapacityFrames() const override { return noCapacity ? 0 : 720-outputQueuedFrames(); }
  bool outputUnderrun() const override { return underrun; }
  bool writeOutput(std::span<const float> samples) override {
    if (rejectWrite) return false;
    if (queueStart<0) queueStart=*now;
    if (firstWrite<0) firstWrite=*now;
    received.insert(received.end(),samples.begin(),samples.end()); sent+=samples.size(); return true;
  }
  void stopOutput() override { ++flushes; queueStart=-1; sent=0; }
  bool forceReceive() override { ++forceReceives; if (!refuseUnkey) ptt=false; return !ptt; }
  void reply(QByteArray bytes) { emit catBytes(bytes); }
  bool writeCat(const QByteArray& cmd) override {
    commands.append(cmd);
    if (!opened) return false;
    bool setter=false;
    if (cmd=="TX1;") { ++keys; if (!refuseKey) ptt=true; setter=true; }
    if (cmd=="TX0;") { ++unkeys; if (!refuseUnkey) ptt=false; setter=true; }
    if (cmd=="FT0;" || cmd=="FT1;") { vfo=cmd[2]-'0'; setter=true; }
    if (cmd.size()==12 && (cmd.startsWith("FA") || cmd.startsWith("FB"))) {
      frequency[cmd[1]=='B']=cmd.mid(2,9).toULongLong(); setter=true;
      if (ptt) ++frequencyChangesWhileKeyed;
    }
    if (cmd.size()==5 && cmd.startsWith("MD")) {
      mode[cmd[2]-'0']=wrongMode ? 2 : cmd[3]<='9' ? cmd[3]-'0' : cmd[3]-'A'+10; setter=true;
    }
    if (setter) { if (echoSetters) reply(cmd); return true; }
    if (silentQueries) return true;
    if (cmd=="FA;" || cmd=="FB;") reply(cmd.left(2)+QByteArray::number(frequency[cmd[1]=='B']).rightJustified(9,'0')+';');
    if (cmd=="MD0;" || cmd=="MD1;") {
      const int m=mode[cmd[2]-'0']; reply(cmd.left(3)+char(m<10 ? '0'+m : 'A'+m-10)+';');
    }
    if (cmd=="FT;") reply(vfo ? "FT1;" : "FT0;");
    if (cmd=="TX;" && !dropPtt) reply(ptt ? "TX1;" : "TX0;");
    if (cmd=="EX010413;") reply("EX0104131;");
    if (cmd=="EX010418;") reply("EX0104181500;");
    if (cmd=="RM4;") reply("RM4"+QByteArray::number(alc).rightJustified(3,'0')+"000;");
    if (cmd=="RM6;") reply("RM6"+QByteArray::number(swr).rightJustified(3,'0')+"000;");
    if (cmd=="RM5;") reply("RM5000000;");
    if (cmd=="PC;") reply("PC1005;");
    return true;
  }
};
}
