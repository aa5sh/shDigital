// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/interoperability/PskReporter.hpp"

#include <QCoreApplication>
#include <QUdpSocket>

#include <cstdlib>
#include <iostream>

namespace {
void require(const bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}
QByteArray hex(const char* text) { return QByteArray::fromHex(QByteArray(text).replace(' ', "")); }
quint16 be16(const QByteArray& data, int at) {
  return static_cast<quint16>((static_cast<quint8>(data[at]) << 8) | static_cast<quint8>(data[at + 1]));
}
}  // namespace

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  using namespace shdigi::psk;

  // Receiver options template, byte for byte as published on pskdev.html.
  require(receiverTemplateSet() == hex("00 03 00 24 99 92 00 03 00 01"
                                       "80 02 FF FF 00 00 76 8F"
                                       "80 04 FF FF 00 00 76 8F"
                                       "80 08 FF FF 00 00 76 8F 00 00"),
          "receiver template matches the published bytes");
  const auto sender = senderTemplateSet();
  require(sender.size() == 60 && be16(sender, 0) == 2 && be16(sender, 2) == 60 &&
              be16(sender, 4) == 0x9993 && be16(sender, 6) == 7,
          "sender template set header");
  require(sender.endsWith(hex("80 0B 00 01 00 00 76 8F 00 96 00 04")),
          "sender template ends with informationSource and flowStartSeconds");

  // Receiver record with no spots matches the published N1DQ example.
  const Receiver n1dq{"N1DQ", "FN42hn", "Homebrew v5.6"};
  const auto header = encodeDatagram(n1dq, {}, 1200960114, 1, 0, false);
  require(header.left(16) == hex("00 0A 00 30 47 95 32 72 00 00 00 01 00 00 00 00"),
          "IPFIX header: version, length, export time, sequence, domain");
  require(header.mid(16) == hex("99 92 00 20 04 4E 31 44 51 06 46 4E 34 32 68 6E"
                                "0D 48 6F 6D 65 62 72 65 77 20 76 35 2E 36 00 00"),
          "receiver record matches the published bytes");

  const QVector<Spot> spots{{"K1ABC", 14'075'500, -12, "FT8", "FN42", 1'800'000'000},
                            {"W9XYZ", 14'076'000, 3, "FT8", "", 1'800'000'015}};
  const auto datagram = encodeDatagram(n1dq, spots, 1'800'000'100, 7, 0x12345678, true);
  require(be16(datagram, 2) == datagram.size(), "datagram length field");
  require(datagram.size() % 4 == 0, "sets are padded to four bytes");
  const auto records = datagram.indexOf(hex("99 93"), 16 + 36 + 60);
  require(records > 0, "sender data set present after the templates");
  require(datagram.mid(records + 4, 6) == hex("05 4B 31 41 42 43"), "first spot callsign");
  require(datagram.mid(records + 10, 4) == hex("00 D6 C6 6C"), "first spot frequency 14075500 Hz");
  require(static_cast<qint8>(datagram[records + 14]) == -12, "first spot SNR");
  require(datagram.mid(records + 15, 4) == hex("03 46 54 38"), "mode FT8");
  require(datagram.mid(records + 19, 5) == hex("04 46 4E 34 32"), "sender locator");
  require(datagram[records + 24] == 1, "informationSource automatically extracted");

  // Rate rules: once per five minutes, once per hour on the same band.
  Reporter reporter;
  QUdpSocket listener;
  require(listener.bind(QHostAddress::LocalHost, 0), "bind test listener");
  reporter.setDestinationForTesting(QHostAddress::LocalHost, listener.localPort());
  reporter.configure(true, n1dq);
  const qint64 t0 = 1'800'000'000'000;
  require(reporter.addSpot(spots[0], t0), "first report accepted");
  require(!reporter.addSpot(spots[0], t0 + 60'000), "repeat within five minutes rejected");
  require(!reporter.addSpot(spots[0], t0 + 10 * 60'000), "same band within the hour rejected");
  auto otherBand = spots[0];
  otherBand.frequencyHz = 7'075'500;
  require(reporter.addSpot(otherBand, t0 + 10 * 60'000), "band change after five minutes accepted");
  require(reporter.flush() == 2, "pending spots sent");
  require(listener.waitForReadyRead(2000), "datagram received");
  QByteArray received(static_cast<int>(listener.pendingDatagramSize()), '\0');
  listener.readDatagram(received.data(), received.size());
  require(received.mid(16, 4) == hex("00 03 00 24"), "first datagram carries templates");
  reporter.configure(false, n1dq);
  require(!reporter.addSpot(spots[1], t0), "disabled reporter ignores spots");
  std::cout << "PSK Reporter tests passed\n";
  return 0;
}
