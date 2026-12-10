// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QNetworkDatagram>
#include <QUdpSocket>
#include <QtEndian>

// Independent wire fixture: a three-port radio, not a second client codec.
class FakeRadio : public QObject {
 public:
  QUdpSocket control, civ, audio;
  QHostAddress clientAddress;
  quint16 controlPort{}, civPort{}, audioPort{};
  quint32 controlId{}, civId{}, audioId{};
  QByteArray streamRequest, login, lastTune;
  QByteArray meterBcd = QByteArray::fromHex("0090");
  QByteArray forwardPowerBcd = QByteArray::fromHex("0000");
  QByteArray swrBcd = QByteArray::fromHex("0000"), alcBcd = QByteArray::fromHex("0000");
  bool rejectStreamRenegotiation{true};
  bool ignoreSwrQueries{}, ignoreAlcQueries{}, ignoreForwardPowerQueries{};
  QByteArray frequencyBcd = QByteArray::fromHex("0040071400");
  QByteArray powerBcd = QByteArray::fromHex("0128");
  quint8 dataInput{3};
  bool ignorePowerQueries{}, ignoreInputQueries{};
  quint8 civAddress{0xa4};
  bool rejectTune{};
  bool transmitting{}, split{}, ignorePttQueries{};
  quint8 pttReplyValue{0};
  int rejectModeCommand{};
  bool ignoreModeQueries{};
  QByteArray radioMode = QByteArray::fromHex("0501");
  QByteArray radioData = QByteArray::fromHex("060001");
  QList<QByteArray> civRequests;
  QList<QByteArray> transmitAudio, streamRequests, civPackets;
  bool rejectTransmitStream{}, ignoreTransmitStream{}, ignoreKey{}, ignoreUnkey{};
  bool wrongStreamSequence{}, wrongStreamToken{};
  bool rejectReceiveRestore{};
  int keyRequests{}, unkeyRequests{};
  quint16 civReplySequence{};
  bool rejectLogin{}, malformedAudio{}, gotQuery{};
  int loginCount{};
  FakeRadio() {
    control.bind(QHostAddress::LocalHost, 0);
    civ.bind(QHostAddress::LocalHost, 0);
    audio.bind(QHostAddress::LocalHost, 0);
    connect(&control, &QUdpSocket::readyRead, this, [this] { receive(control, 0); });
    connect(&civ, &QUdpSocket::readyRead, this, [this] { receive(civ, 1); });
    connect(&audio, &QUdpSocket::readyRead, this, [this] { receive(audio, 2); });
  }
  QByteArray packet(int size, quint16 type, quint32 client, quint16 seq = 0) {
    QByteArray p(size, 0);
    qToLittleEndian<quint32>(size, p.data());
    qToLittleEndian(type, p.data() + 4); qToLittleEndian(seq, p.data() + 6);
    qToLittleEndian<quint32>(0x12345678, p.data() + 8);
    qToLittleEndian(client, p.data() + 12); return p;
  }
  void send(QUdpSocket& socket, QByteArray p, quint16 port) {
    socket.writeDatagram(p, clientAddress, port);
  }
  void sendAudio(quint16 seq) {
    auto p = packet(32, 0, audioId, seq);
    qToBigEndian<quint16>(malformedAudio ? 10 : 8, p.data() + 22);
    qToLittleEndian<qint16>(16384, p.data() + 24);
    qToLittleEndian<qint16>(-16384, p.data() + 26);
    send(audio, p, audioPort);
  }
  void receive(QUdpSocket& socket, int channel) {
    while (socket.hasPendingDatagrams()) {
      const auto d = socket.receiveDatagram(); const auto p = d.data();
      if (p.size() < 16) continue;
      clientAddress = d.senderAddress();
      auto& port = channel == 0 ? controlPort : channel == 1 ? civPort : audioPort;
      auto& id = channel == 0 ? controlId : channel == 1 ? civId : audioId;
      const auto type = qFromLittleEndian<quint16>(p.constData() + 4);
      if (type == 3) {
        port = d.senderPort(); id = qFromLittleEndian<quint32>(p.constData() + 8);
      }
      if (port != d.senderPort() || id != qFromLittleEndian<quint32>(p.constData() + 8)) continue;
      if (type == 3 || type == 6) { send(socket, packet(16, type == 3 ? 4 : 6, id), port); continue; }
      if (type == 7 && p.size() == 21 && !p[16]) {
        auto reply = packet(21, 7, id, qFromLittleEndian<quint16>(p.constData() + 6));
        reply[16] = 1; reply.replace(17, 4, p.mid(17, 4));
        send(socket, reply, port); continue;
      }
      if (type != 0) continue;
      if (channel == 0 && p.size() == 128) {
        login = p;
        if (++loginCount == 1) {
          send(socket, packet(16, 1, id, qFromLittleEndian<quint16>(p.constData() + 6)), port);
          continue;
        }
        auto reply = packet(96, 0, id);
        reply[26] = p[26]; reply[27] = p[27];
        qToLittleEndian<quint32>(0x11223344, reply.data() + 28);
        if (rejectLogin) qToLittleEndian<quint32>(0xfeffffff, reply.data() + 48);
        send(socket, reply, port);
      } else if (channel == 0 && p.size() == 64 && p[21] == 2) {
        auto reply = packet(168, 0, id);
        reply[64] = 1; reply[66] = 0x11;
        reply.replace(82, 6, "IC-705"); reply[148] = char(civAddress);
        send(socket, reply, port);
      } else if (channel == 0 && p.size() == 144) {
        streamRequest = p;
        streamRequests.append(p);
        if (p[113] && ignoreTransmitStream) continue;
        auto reply = packet(80, 0, id);
        reply.replace(22, 2, p.mid(22, 2));
        reply.replace(26, 6, p.mid(26, 6));
        if (p[113] && wrongStreamSequence) reply[22] ^= 1;
        if (p[113] && wrongStreamToken) reply[28] ^= 1;
        if (p[113] && rejectTransmitStream) reply[48] = 1;
        if (rejectStreamRenegotiation && streamRequests.size() > 1 &&
            p.mid(22,2) != streamRequests.front().mid(22,2)) reply[48] = 1;
        if (!p[113] && rejectReceiveRestore && streamRequests.size() > 1) reply[48] = 1;
        qToBigEndian(civ.localPort(), reply.data() + 66);
        qToBigEndian(audio.localPort(), reply.data() + 70);
        send(socket, reply, port);
      } else if (channel == 2 && p.size() == 504) {
        transmitAudio.append(p);
      } else if (channel == 1 && p.size() > 21 && quint8(p[16]) == 0xc1) {
        gotQuery = true;
        const auto request = p.mid(21);
        civPackets.append(p);
        civRequests.append(request);
        if (ignoreModeQueries && (quint8(request[4]) == 4 ||
            (quint8(request[4]) == 0x1a && request.size() == 7))) continue;
        if (ignorePttQueries && quint8(request[4]) == 0x1c && request.size() == 7) continue;
        if (ignorePowerQueries && quint8(request[4]) == 0x14) continue;
        if (ignoreInputQueries && request.mid(4, 4) == QByteArray::fromHex("1a050119")) continue;
        // RTTY mark/shift queries (1A 05 0050/0051) are the same length as a
        // DATA-mode set (1A 06 01 01); they must not change radioData.
        if (request.size() == 9 && request.mid(4, 3) == QByteArray::fromHex("1a0500")) continue;
        if (quint8(request[4]) == 0x15 &&
            ((request[5] == 0x11 && ignoreForwardPowerQueries) ||
             (request[5] == 0x12 && ignoreSwrQueries) ||
             (request[5] == 0x13 && ignoreAlcQueries))) continue;
        QByteArray frame = QByteArray::fromHex("fefee0a403");
        frame[3] = char(civAddress);
        if (request.size() == 11 && quint8(request[4]) == 5) {
          lastTune = request;
          if (!rejectTune) frequencyBcd = request.mid(5, 5);
          frame[4] = char(rejectTune ? 0xfa : 0xfb);
        } else if (request.size() == 8 && quint8(request[4]) == 6) {
          if (rejectModeCommand != 6) radioMode = request.mid(5, 2);
          frame[4] = char(rejectModeCommand == 6 ? 0xfa : 0xfb);
        } else if (quint8(request[4]) == 0x14) {
          frame[4] = 0x14; frame.append(char(0x0a)); frame.append(powerBcd);
        } else if (request.mid(4, 4) == QByteArray::fromHex("1a050119")) {
          frame[4] = 0x1a; frame.append(QByteArray::fromHex("050119")); frame.append(char(dataInput));
        } else if (request.size() == 9 && quint8(request[4]) == 0x1a) {
          if (rejectModeCommand != 0x1a) radioData = request.mid(5, 3);
          frame[4] = char(rejectModeCommand == 0x1a ? 0xfa : 0xfb);
        } else if (quint8(request[4]) == 4) {
          frame[4] = 4; frame.append(radioMode);
        } else if (quint8(request[4]) == 0x1a) {
          frame[4] = 0x1a; frame.append(radioData);
        } else if (quint8(request[4]) == 0x1c && request.size() == 8) {
          if (request[6]) { ++keyRequests; if (!ignoreKey) transmitting = true; }
          else { ++unkeyRequests; if (!ignoreUnkey) transmitting = false; }
          frame[4] = char(0xfb);
        } else if (quint8(request[4]) == 0x1c) {
          frame[4] = 0x1c; frame.append(char(0)); frame.append(char(transmitting ? 1 : pttReplyValue));
        } else if (quint8(request[4]) == 0x0f) {
          frame[4] = 0x0f; frame.append(char(split ? 1 : 0));
        } else if (quint8(request[4]) == 0x15) {
          frame[4] = 0x15; frame.append(request[5]);
          frame.append(request[5] == 0x11 ? forwardPowerBcd : request[5] == 0x12 ? swrBcd :
                       request[5] == 0x13 ? alcBcd : meterBcd);
        } else frame.append(frequencyBcd);
        frame.append(char(0xfd));
        auto reply = packet(21 + frame.size(), 0, id, civReplySequence++);
        reply[16] = char(0xc1); qToLittleEndian<quint16>(frame.size(), reply.data() + 17);
        reply.replace(21, frame.size(), frame); send(socket, reply, port);
      }
    }
  }
};

