// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/interoperability/PskReporter.hpp"

#include <QDateTime>
#include <QHostInfo>

#include <algorithm>

namespace shdigi::psk {
namespace {
constexpr quint16 receiverTemplateId = 0x9992;
constexpr quint16 senderTemplateId = 0x9993;
constexpr quint32 enterprise = 30351;

void put16(QByteArray& out, quint16 value) {
  out.append(static_cast<char>(value >> 8));
  out.append(static_cast<char>(value & 0xFF));
}
void put32(QByteArray& out, quint32 value) {
  for (int shift = 24; shift >= 0; shift -= 8) out.append(static_cast<char>((value >> shift) & 0xFF));
}
void set16(QByteArray& out, int at, quint16 value) {
  out[at] = static_cast<char>(value >> 8);
  out[at + 1] = static_cast<char>(value & 0xFF);
}
void putField(QByteArray& out, quint16 element, quint16 length) {
  put16(out, static_cast<quint16>(0x8000 | element));
  put16(out, length);
  put32(out, enterprise);
}
void putString(QByteArray& out, const QString& text) {
  auto bytes = text.toUtf8();
  if (bytes.size() > 254) bytes.truncate(254);
  out.append(static_cast<char>(bytes.size()));
  out.append(bytes);
}
void pad(QByteArray& out) {
  while (out.size() % 4) out.append('\0');
}
// Wraps records in a set header whose length includes padding.
QByteArray set(quint16 id, QByteArray body) {
  QByteArray out;
  put16(out, id);
  put16(out, 0);
  out.append(body);
  pad(out);
  set16(out, 2, static_cast<quint16>(out.size()));
  return out;
}
}  // namespace

QByteArray receiverTemplateSet() {
  QByteArray body;
  put16(body, receiverTemplateId);
  put16(body, 3);  // field count
  put16(body, 1);  // scope field count
  putField(body, 2, 0xFFFF);  // receiverCallsign
  putField(body, 4, 0xFFFF);  // receiverLocator
  putField(body, 8, 0xFFFF);  // decodingSoftware
  return set(3, body);
}

QByteArray senderTemplateSet() {
  QByteArray body;
  put16(body, senderTemplateId);
  put16(body, 7);
  putField(body, 1, 0xFFFF);  // senderCallsign
  putField(body, 5, 4);       // frequency
  putField(body, 6, 1);       // sNR
  putField(body, 10, 0xFFFF); // mode
  putField(body, 3, 0xFFFF);  // senderLocator
  putField(body, 11, 1);      // informationSource
  put16(body, 150);           // flowStartSeconds (IANA)
  put16(body, 4);
  return set(2, body);
}

QByteArray encodeDatagram(const Receiver& receiver, const QVector<Spot>& spots,
                          quint32 exportTime, quint32 sequence,
                          quint32 observationDomain, bool includeTemplates) {
  QByteArray out;
  put16(out, 0x000A);
  put16(out, 0);
  put32(out, exportTime);
  put32(out, sequence);
  put32(out, observationDomain);
  if (includeTemplates) out.append(receiverTemplateSet()).append(senderTemplateSet());
  QByteArray receiverRecord;
  putString(receiverRecord, receiver.call);
  putString(receiverRecord, receiver.locator);
  putString(receiverRecord, receiver.software);
  out.append(set(receiverTemplateId, receiverRecord));
  if (!spots.isEmpty()) {
    QByteArray records;
    for (const auto& spot : spots) {
      putString(records, spot.call);
      put32(records, static_cast<quint32>(std::min<quint64>(spot.frequencyHz, 0xFFFFFFFFULL)));
      records.append(static_cast<char>(static_cast<qint8>(std::clamp(spot.snrDb, -128, 127))));
      putString(records, spot.mode);
      putString(records, spot.locator);
      records.append(static_cast<char>(1));  // automatically extracted
      put32(records, spot.utcSeconds);
    }
    out.append(set(senderTemplateId, records));
  }
  set16(out, 2, static_cast<quint16>(out.size()));
  return out;
}

Reporter::Reporter(QObject* parent) : QObject(parent) {
  domain_ = static_cast<quint32>(random_());
  timer_.setSingleShot(true);
  connect(&timer_, &QTimer::timeout, this, [this] { flush(); scheduleNext(); });
}

Reporter::~Reporter() {
  if (enabled_) flush();
}

void Reporter::configure(bool enabled, const Receiver& receiver) {
  if (enabled_ && (!enabled || receiver.call != receiver_.call)) flush();
  enabled_ = enabled && !receiver.call.isEmpty() && !receiver.locator.isEmpty();
  if (receiver.call != receiver_.call) reported_.clear();
  receiver_ = receiver;
  if (!enabled_) {
    pending_.clear();
    timer_.stop();
    return;
  }
  if (destination_.isNull()) resolve();
  if (!timer_.isActive()) scheduleNext();
}

void Reporter::scheduleNext() {
  if (!enabled_) return;
  // Five minutes plus jitter so uploads never align to the clock.
  std::uniform_int_distribution<int> jitter(0, 30'000);
  timer_.start(300'000 + jitter(random_));
}

void Reporter::resolve() {
  if (resolving_) return;
  resolving_ = true;
  QHostInfo::lookupHost(QStringLiteral("report.pskreporter.info"), this, [this](const QHostInfo& info) {
    resolving_ = false;
    for (const auto& address : info.addresses())
      if (address.protocol() == QAbstractSocket::IPv4Protocol) { destination_ = address; return; }
    if (!info.addresses().isEmpty()) destination_ = info.addresses().first();
    else emit error(QStringLiteral("PSK Reporter: cannot resolve report.pskreporter.info"));
  });
}

void Reporter::setDestinationForTesting(const QHostAddress& address, quint16 port) {
  destination_ = address;
  port_ = port;
}

bool Reporter::addSpot(const Spot& spot, qint64 nowMilliseconds) {
  if (!enabled_ || spot.call.isEmpty() || spot.mode.isEmpty() || !spot.frequencyHz) return false;
  const auto call = spot.call.toUpper();
  const quint64 bandMHz = spot.frequencyHz / 1'000'000ULL;
  if (const auto found = reported_.constFind(call); found != reported_.cend()) {
    const auto age = nowMilliseconds - found->at;
    // At most once per five minutes; once per hour unless the band changed.
    if (age < 5 * 60'000 || (age < 60 * 60'000 && found->bandMHz == bandMHz)) return false;
  }
  reported_.insert(call, {nowMilliseconds, bandMHz});
  auto queued = spot;
  queued.call = call;
  pending_.push_back(queued);
  if (pending_.size() >= maximumSpotsPerDatagram) flush();
  return true;
}

int Reporter::flush() {
  if (!enabled_ || pending_.isEmpty()) return 0;
  if (destination_.isNull()) { resolve(); return 0; }
  const auto now = QDateTime::currentMSecsSinceEpoch();
  int sent = 0;
  while (!pending_.isEmpty()) {
    const auto count = std::min<qsizetype>(pending_.size(), maximumSpotsPerDatagram);
    const auto batch = pending_.mid(0, count);
    // Templates go in the first three datagrams, then at least hourly.
    const bool templates = datagramsSent_ < 3 || now - templatesSentAt_ >= 60 * 60'000;
    const auto datagram = encodeDatagram(receiver_, batch, static_cast<quint32>(now / 1000),
                                         sequence_, domain_, templates);
    if (socket_.writeDatagram(datagram, destination_, port_) < 0) {
      emit error(QStringLiteral("PSK Reporter upload failed: %1").arg(socket_.errorString()));
      break;
    }
    if (templates) templatesSentAt_ = now;
    ++datagramsSent_;
    sequence_ += static_cast<quint32>(count);
    sent += static_cast<int>(count);
    pending_.remove(0, count);
  }
  // Keep the reported-call table bounded.
  for (auto it = reported_.begin(); it != reported_.end();)
    it = now - it->at > 60 * 60'000 ? reported_.erase(it) : std::next(it);
  return sent;
}

}  // namespace shdigi::psk
