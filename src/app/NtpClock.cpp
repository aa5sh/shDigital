// SPDX-License-Identifier: GPL-3.0-or-later
#include "NtpClock.hpp"

#include <QDateTime>
#include <QHostInfo>
#include <QNetworkDatagram>
#include <QtEndian>

#include <cmath>

namespace {
constexpr quint64 unixEpochInNtpSeconds = 2'208'988'800ULL;
constexpr int checkIntervalMilliseconds = 15 * 60 * 1000;
constexpr int retryMilliseconds = 60 * 1000;
constexpr int replyTimeoutMilliseconds = 3000;
constexpr int wakeWatchMilliseconds = 30 * 1000;
constexpr qint64 freshMilliseconds = 30 * 60 * 1000;
constexpr qint64 maximumRoundTripMilliseconds = 1000;
// A wall clock that moves this much more (or less) than the monotonic clock
// was stepped, or the computer slept: measure again.
constexpr qint64 clockJumpMilliseconds = 5000;
constexpr int packetBytes = 48;
}  // namespace

NtpClock::NtpClock(QObject* parent)
    : QObject(parent), socket_(this), periodic_(this), wakeWatch_(this), timeout_(this) {
  periodic_.setInterval(checkIntervalMilliseconds);
  wakeWatch_.setInterval(wakeWatchMilliseconds);
  timeout_.setSingleShot(true);
  timeout_.setInterval(replyTimeoutMilliseconds);
  connect(&periodic_, &QTimer::timeout, this, &NtpClock::checkNow);
  connect(&wakeWatch_, &QTimer::timeout, this, &NtpClock::watchForWake);
  connect(&timeout_, &QTimer::timeout, this, [this] {
    requestTimestamp_ = 0;  // A late reply is not used.
    if (running_) QTimer::singleShot(retryMilliseconds, this, [this] {
      if (running_ && !timeout_.isActive() && requestTimestamp_ == 0) checkNow();
    });
  });
  connect(&socket_, &QUdpSocket::readyRead, this, &NtpClock::readPending);
}

QString NtpClock::defaultServer() {
#if defined(Q_OS_MACOS) || defined(Q_OS_IOS)
  return QStringLiteral("time.apple.com");
#elif defined(Q_OS_WIN)
  return QStringLiteral("time.windows.com");
#else
  return QStringLiteral("pool.ntp.org");
#endif
}

void NtpClock::start(const QString& server, const quint16 port) {
  server_ = server.isEmpty() ? defaultServer() : server;
  port_ = port;
  if (socket_.state() != QAbstractSocket::BoundState &&
      !socket_.bind(QHostAddress::Any, 0)) return;
  running_ = true;
  monotonic_.start();
  wallAtWatch_ = QDateTime::currentMSecsSinceEpoch();
  periodic_.start();
  wakeWatch_.start();
  checkNow();
}

void NtpClock::stop() {
  running_ = false;
  periodic_.stop();
  wakeWatch_.stop();
  timeout_.stop();
  requestTimestamp_ = 0;
  if (lookupId_ >= 0) QHostInfo::abortHostLookup(lookupId_);
  lookupId_ = -1;
  socket_.close();
  if (offsetSeconds_) {
    offsetSeconds_.reset();
    emit offsetChanged();
  }
}

std::optional<double> NtpClock::offsetSeconds() const {
  if (!offsetSeconds_ || !measuredAt_.isValid() || measuredAt_.elapsed() > freshMilliseconds)
    return std::nullopt;
  return offsetSeconds_;
}

void NtpClock::checkNow() {
  if (!running_ || timeout_.isActive() || lookupId_ >= 0) return;
  if (QHostAddress literal; literal.setAddress(server_)) {
    send(literal);
    return;
  }
  lookupId_ = QHostInfo::lookupHost(server_, this, [this](const QHostInfo& info) {
    lookupId_ = -1;
    if (!running_) return;
    const auto addresses = info.addresses();
    for (const auto& address : addresses)
      if (address.protocol() == QAbstractSocket::IPv4Protocol) { send(address); return; }
    if (!addresses.isEmpty()) send(addresses.front());
    else timeout_.start(0);  // Unresolved: retry later.
  });
}

void NtpClock::send(const QHostAddress& address) {
  QByteArray request(packetBytes, '\0');
  request[0] = static_cast<char>(0x23);  // LI 0, version 4, mode 3 (client).
  requestMilliseconds_ = QDateTime::currentMSecsSinceEpoch();
  requestTimestamp_ = toNtp(requestMilliseconds_);
  qToBigEndian(requestTimestamp_, request.data() + 40);
  queried_ = address;
  if (socket_.writeDatagram(request, address, port_) != packetBytes) {
    requestTimestamp_ = 0;
    timeout_.start(0);
    return;
  }
  timeout_.start();
}

void NtpClock::readPending() {
  while (socket_.hasPendingDatagrams()) {
    const auto datagram = socket_.receiveDatagram();
    const qint64 received = QDateTime::currentMSecsSinceEpoch();
    const auto data = datagram.data();
    if (requestTimestamp_ == 0 || data.size() < packetBytes ||
        datagram.senderPort() != port_ || !datagram.senderAddress().isEqual(
            queried_, QHostAddress::TolerantConversion))
      continue;
    const auto* bytes = reinterpret_cast<const uchar*>(data.constData());
    const int leap = bytes[0] >> 6, version = (bytes[0] >> 3) & 7, mode = bytes[0] & 7;
    const int stratum = bytes[1];
    // Unsynchronized servers, kiss-o'-death and replies to someone else's
    // request (the originate time must echo ours) are ignored.
    if (leap == 3 || mode != 4 || version < 3 || stratum < 1 || stratum > 15 ||
        qFromBigEndian<quint64>(bytes + 24) != requestTimestamp_)
      continue;
    const auto offset = offsetMilliseconds(requestMilliseconds_,
                                           fromNtp(qFromBigEndian<quint64>(bytes + 32)),
                                           fromNtp(qFromBigEndian<quint64>(bytes + 40)), received);
    requestTimestamp_ = 0;
    timeout_.stop();
    if (!offset) continue;
    offsetSeconds_ = *offset / 1000.0;
    measuredAt_.start();
    emit offsetChanged();
  }
}

void NtpClock::watchForWake() {
  const qint64 wall = QDateTime::currentMSecsSinceEpoch();
  const qint64 monotonic = monotonic_.restart();
  const qint64 wallElapsed = wall - wallAtWatch_;
  wallAtWatch_ = wall;
  if (std::llabs(wallElapsed - monotonic) > clockJumpMilliseconds) checkNow();
}

quint64 NtpClock::toNtp(const qint64 unixMilliseconds) {
  const quint64 seconds = static_cast<quint64>(unixMilliseconds / 1000) + unixEpochInNtpSeconds;
  const quint64 fraction = (static_cast<quint64>(unixMilliseconds % 1000) << 32) / 1000;
  return ((seconds & 0xffff'ffffULL) << 32) | fraction;
}

qint64 NtpClock::fromNtp(const quint64 ntp) {
  quint64 seconds = ntp >> 32;
  // Era 1 begins in 2036: small second counts are past the 32-bit rollover.
  if (seconds < 0x8000'0000ULL) seconds += 0x1'0000'0000ULL;
  const quint64 milliseconds = ((ntp & 0xffff'ffffULL) * 1000 + 0x8000'0000ULL) >> 32;
  return static_cast<qint64>((seconds - unixEpochInNtpSeconds) * 1000 + milliseconds);
}

std::optional<double> NtpClock::offsetMilliseconds(const qint64 sent, const qint64 serverReceived,
                                                   const qint64 serverSent, const qint64 received) {
  const qint64 roundTrip = (received - sent) - (serverSent - serverReceived);
  if (roundTrip < 0 || roundTrip > maximumRoundTripMilliseconds) return std::nullopt;
  return ((serverReceived - sent) + (serverSent - received)) / 2.0;
}
