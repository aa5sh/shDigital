// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/interoperability/WsjtMessageCodec.hpp"

#include <QDataStream>
#include <QDateTime>
#include <QTimeZone>

#include <cstdlib>
#include <iostream>

namespace {
void require(const bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}

void configure(QDataStream& stream) {
  stream.setVersion(QDataStream::Qt_5_4);
  stream.setByteOrder(QDataStream::BigEndian);
}

void checkHeader(QDataStream& stream, const quint32 expectedType) {
  quint32 actualMagic{}, actualSchema{}, type{};
  QByteArray id;
  stream >> actualMagic >> actualSchema >> type >> id;
  require(actualMagic == shdigi::wsjt::magic, "magic number");
  require(actualSchema == 3 && type == expectedType, "schema and type");
  require(id == "shDigital", "client id");
}
}  // namespace

int main() {
  auto heartbeatBytes = shdigi::wsjt::heartbeat("shDigital", "0.1.0");
  QDataStream heartbeat(heartbeatBytes);
  configure(heartbeat);
  checkHeader(heartbeat, 0);
  quint32 maximumSchema{};
  QByteArray version, revision;
  heartbeat >> maximumSchema >> version >> revision;
  require(maximumSchema == 3 && version == "0.1.0", "heartbeat payload");

  auto statusBytes = shdigi::wsjt::status(
      "shDigital", {.dialFrequencyHz = 14'074'000, .mode = "FT8",
                  .txMode = "FT8", .deCall = "AA5SH", .deGrid = "EM00",
                  .transmitReceivePeriod = 15});
  QDataStream status(statusBytes);
  configure(status);
  checkHeader(status, 1);
  quint64 dialFrequency{};
  QByteArray statusMode;
  status >> dialFrequency >> statusMode;
  require(dialFrequency == 14'074'000 && statusMode == "FT8",
          "status dial frequency and mode");

  auto decodeBytes = shdigi::wsjt::decode(
      "shDigital", {.time = QTime(12, 34, 45), .snr = -17,
                  .deltaTimeSeconds = 0.125, .deltaFrequencyHz = 1450,
                  .mode = "FT8", .text = "CQ K1ABC FN42"});
  QDataStream decode(decodeBytes);
  configure(decode);
  checkHeader(decode, 2);
  bool isNew{}, lowConfidence{}, offAir{};
  QTime time;
  qint32 snr{};
  double dt{};
  quint32 df{};
  QByteArray mode, text;
  decode >> isNew >> time >> snr >> dt >> df >> mode >> text
         >> lowConfidence >> offAir;
  require(isNew && time == QTime(12, 34, 45) && snr == -17,
          "decode time and SNR");
  require(dt == 0.125 && df == 1450 && mode == "FT8" &&
              text == "CQ K1ABC FN42" && !lowConfidence && !offAir,
          "decode payload");

  const auto when = QDateTime(QDate(2026, 10, 14), QTime(12, 0),
                              QTimeZone::UTC);
  auto loggedBytes = shdigi::wsjt::qsoLogged(
      "shDigital", {.timeOff = when, .dxCall = "K1ABC", .dxGrid = "FN42",
                  .frequencyHz = 14'074'000, .mode = "FT8",
                  .reportSent = "-10", .reportReceived = "-08",
                  .timeOn = when.addSecs(-60), .operatorCall = "AA5SH",
                  .myCall = "AA5SH", .myGrid = "EM00"});
  QDataStream logged(loggedBytes);
  configure(logged);
  checkHeader(logged, 5);
  QDateTime timeOff;
  QByteArray dxCall, dxGrid;
  quint64 frequency{};
  logged >> timeOff >> dxCall >> dxGrid >> frequency >> mode;
  require(timeOff == when && dxCall == "K1ABC" && dxGrid == "FN42" &&
              frequency == 14'074'000 && mode == "FT8",
          "logged QSO prefix");

  const auto clearBytes = shdigi::wsjt::clear("shDigital");
  QDataStream clear(clearBytes);
  configure(clear);
  checkHeader(clear, 3);
  require(clear.atEnd(), "clear has no payload");
  return 0;
}
