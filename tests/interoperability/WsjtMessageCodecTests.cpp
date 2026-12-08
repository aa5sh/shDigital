// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/interoperability/WsjtMessageCodec.hpp"
#include "shdigi/interoperability/WsjtUdpReporter.hpp"

#include <QCoreApplication>
#include <QDataStream>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QUdpSocket>
#include <QDateTime>
#include <QTimeZone>

#include <cstdlib>
#include <functional>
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

// A server-to-client message, as GridTracker/JTAlert would send it.
QByteArray serverMessage(const quint32 type, const QByteArray& id,
                         const std::function<void(QDataStream&)>& payload = {},
                         const quint32 schema = 3) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  configure(stream);
  stream << shdigi::wsjt::magic << schema << type << id;
  if (payload) payload(stream);
  return bytes;
}

// QColor stream layout: spec (1 = RGB), alpha, red, green, blue, pad.
void writeColor(QDataStream& stream, const qint8 spec, const quint8 red,
                const quint8 green, const quint8 blue) {
  stream << spec << quint16{0xffff} << quint16(red * 0x101) << quint16(green * 0x101)
         << quint16(blue * 0x101) << quint16{0};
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

  // Inbound: Reply carries the double-clicked decode.
  using shdigi::wsjt::InboundType;
  const auto reply = shdigi::wsjt::parseInbound(serverMessage(4, "WSJT-X", [](QDataStream& s) {
    s << QTime(12, 34, 45) << qint32{-17} << 0.25 << quint32{1450} << QByteArray("~")
      << QByteArray("CQ K1ABC FN42") << false << quint8{0};
  }));
  require(reply && reply->type == InboundType::reply && reply->id == "WSJT-X" &&
              reply->time == QTime(12, 34, 45) && reply->snr == -17 &&
              reply->deltaFrequencyHz == 1450 && reply->text == "CQ K1ABC FN42",
          "reply parsed");
  const auto halt = shdigi::wsjt::parseInbound(serverMessage(8, "WSJT-X", [](QDataStream& s) { s << true; }));
  require(halt && halt->type == InboundType::haltTx && halt->autoTxOnly, "halt tx parsed");
  const auto highlight = shdigi::wsjt::parseInbound(serverMessage(13, "WSJT-X", [](QDataStream& s) {
    s << QByteArray("JA1XYZ");
    writeColor(s, 1, 0x12, 0xab, 0xff);
    writeColor(s, 0, 0, 0, 0);
    s << true;
  }));
  require(highlight && highlight->callsign == "JA1XYZ" && highlight->background == "#12abff" &&
              highlight->foreground.isEmpty() && highlight->highlightLast,
          "highlight colors parsed");
  const auto clearBoth = shdigi::wsjt::parseInbound(serverMessage(3, "WSJT-X", [](QDataStream& s) { s << quint8{0}; }));
  require(clearBoth && clearBoth->type == InboundType::clear && clearBoth->window == 0, "clear window parsed");
  const auto oldClear = shdigi::wsjt::parseInbound(serverMessage(3, "WSJT-X", {}, 2));
  require(oldClear && oldClear->window == 2, "schema 2 clear means both windows");
  require(shdigi::wsjt::parseInbound(serverMessage(7, "WSJT-X"))->type == InboundType::replay, "replay parsed");
  // Malformed, truncated, foreign or unsupported datagrams are rejected.
  auto truncated = serverMessage(4, "WSJT-X", [](QDataStream& s) { s << QTime(1, 2, 3) << qint32{-1}; });
  require(!shdigi::wsjt::parseInbound(truncated), "truncated reply rejected");
  require(!shdigi::wsjt::parseInbound(QByteArray("not wsjt")), "foreign datagram rejected");
  require(!shdigi::wsjt::parseInbound(serverMessage(0, "WSJT-X", [](QDataStream& s) {
            s << quint32{3} << QByteArray("x") << QByteArray(); })),
          "client message types are not acted on");
  require(!shdigi::wsjt::parseInbound(serverMessage(8, "", [](QDataStream& s) { s << false; })),
          "messages without an id rejected");

  // Over loopback: replies to our port reach the app only for our id.
  int argc = 1;
  char name[] = "wsjt";
  char* argv[] = {name, nullptr};
  QCoreApplication app(argc, argv);
  QUdpSocket server;
  require(server.bind(QHostAddress::LocalHost, 0), "server bind");
  shdigi::wsjt::UdpReporter reporter;
  std::vector<shdigi::wsjt::InboundMessage> received;
  QObject::connect(&reporter, &shdigi::wsjt::UdpReporter::messageReceived,
                   [&](const shdigi::wsjt::InboundMessage& message) { received.push_back(message); });
  reporter.configure(true, QStringLiteral("127.0.0.1"), server.localPort());
  const auto waitFor = [&](const std::function<bool()>& done) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 3000) {
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
      server.waitForReadyRead(20);
    }
    return done();
  };
  QNetworkDatagram hello;
  require(waitFor([&] {
    while (server.hasPendingDatagrams()) hello = server.receiveDatagram();
    return hello.isValid();
  }), "heartbeat reaches the server");
  const auto replyTo = [&](const QByteArray& datagram) {
    server.writeDatagram(datagram, hello.senderAddress(), static_cast<quint16>(hello.senderPort()));
  };
  replyTo(serverMessage(8, "OtherClient", [](QDataStream& s) { s << false; }));
  replyTo(serverMessage(8, "WSJT-X", [](QDataStream& s) { s << false; }));
  require(waitFor([&] { return !received.empty(); }), "halt delivered");
  require(received.size() == 1 && received.front().type == InboundType::haltTx &&
              !received.front().autoTxOnly,
          "only our client id is delivered");
  // Pointed at another server, the reporter ignores this computer's sender.
  reporter.configure(true, QStringLiteral("192.0.2.1"), 2237);  // TEST-NET-1: never us.
  received.clear();
  server.writeDatagram(serverMessage(8, "WSJT-X", [](QDataStream& s) { s << false; }),
                       QHostAddress::LocalHost, reporter.localPort());
  waitFor([] { return false; });  // Wait out the window so a datagram would arrive.
  require(received.empty(), "messages from other senders are ignored");
  return 0;
}
