// SPDX-License-Identifier: GPL-3.0-or-later
#include "DxCluster.hpp"

#include <QRegularExpression>
#include <QTcpSocket>
#include <algorithm>
#include <cmath>

DxCluster::DxCluster(QObject* parent) : QObject(parent) {
  reconnect_.setSingleShot(true);
  connect(&reconnect_, &QTimer::timeout, this, &DxCluster::connectNow);
  // Some nodes greet without a recognisable prompt; send the call anyway.
  loginFallback_.setSingleShot(true);
  loginFallback_.setInterval(5000);
  connect(&loginFallback_, &QTimer::timeout, this, &DxCluster::sendLogin);
  prune_.setInterval(60'000);
  connect(&prune_, &QTimer::timeout, this, [this] {
    const auto before = spots_.size();
    prune(QDateTime::currentDateTimeUtc());
    if (spots_.size() != before) emit spotsChanged();
  });
  prune_.start();
}

DxCluster::~DxCluster() {
  if (socket_) {
    socket_->disconnect(this);
    socket_->abort();
  }
}

void DxCluster::configure(bool enabled, const QString& host, quint16 port, const QString& callsign) {
  const auto cleanHost = host.trimmed();
  const auto cleanCall = callsign.trimmed().toUpper();
  const bool usable = enabled && !cleanHost.isEmpty() && port > 0 && !cleanCall.isEmpty();
  const bool same = usable == enabled_ && cleanHost == host_ && port == port_ && cleanCall == callsign_;
  if (same && (socket_ || !usable)) return;
  enabled_ = usable;
  host_ = cleanHost;
  port_ = port;
  callsign_ = cleanCall;
  disconnectNow();
  if (!usable) {
    setStatus(enabled ? QStringLiteral("DX cluster needs a host, port and your callsign")
                      : QStringLiteral("DX cluster off"));
    if (!spots_.isEmpty()) {
      spots_.clear();
      emit spotsChanged();
    }
    return;
  }
  reconnectDelayS_ = 15;
  connectNow();
}

void DxCluster::connectNow() {
  if (!enabled_) return;
  disconnectNow();
  socket_ = new QTcpSocket(this);
  connect(socket_, &QTcpSocket::connected, this, [this] {
    setStatus(QStringLiteral("Connected to %1:%2, logging in").arg(host_).arg(port_));
    loginFallback_.start();
  });
  connect(socket_, &QTcpSocket::readyRead, this, &DxCluster::readSocket);
  connect(socket_, &QTcpSocket::disconnected, this, [this] {
    setStatus(QStringLiteral("Disconnected from %1; retrying in %2 s").arg(host_).arg(reconnectDelayS_));
    scheduleReconnect();
  });
  connect(socket_, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
    if (!socket_ || socket_->state() == QAbstractSocket::ConnectedState) return;
    setStatus(QStringLiteral("%1:%2 — %3; retrying in %4 s")
                  .arg(host_).arg(port_).arg(socket_->errorString()).arg(reconnectDelayS_));
    scheduleReconnect();
  });
  setStatus(QStringLiteral("Connecting to %1:%2").arg(host_).arg(port_));
  socket_->connectToHost(host_, port_);
}

void DxCluster::disconnectNow() {
  reconnect_.stop();
  loginFallback_.stop();
  buffer_.clear();
  loginSent_ = false;
  loggedIn_ = false;
  if (socket_) {
    socket_->disconnect(this);
    socket_->abort();
    socket_->deleteLater();
    socket_ = nullptr;
  }
}

void DxCluster::scheduleReconnect() {
  if (!enabled_ || reconnect_.isActive()) return;
  loginFallback_.stop();
  loggedIn_ = false;
  reconnect_.start(reconnectDelayS_ * 1000);
  reconnectDelayS_ = std::min(reconnectDelayS_ * 2, 300);
}

void DxCluster::sendLogin() {
  if (!socket_ || loginSent_ || socket_->state() != QAbstractSocket::ConnectedState) return;
  loginFallback_.stop();
  loginSent_ = true;
  loggedIn_ = true;
  reconnectDelayS_ = 15;
  socket_->write((callsign_ + QStringLiteral("\r\n")).toLatin1());
  setStatus(QStringLiteral("Connected to %1:%2 as %3").arg(host_).arg(port_).arg(callsign_));
}

void DxCluster::readSocket() {
  if (!socket_) return;
  const auto data = socket_->readAll();
  // Drop telnet option negotiation (IAC verb option); nodes work without it.
  for (qsizetype i = 0; i < data.size(); ++i) {
    const auto byte = static_cast<unsigned char>(data[i]);
    if (byte == 0xFF && i + 1 < data.size()) {
      const auto verb = static_cast<unsigned char>(data[i + 1]);
      i += (verb >= 0xFB && verb <= 0xFE) ? 2 : 1;
      continue;
    }
    if (byte != '\r' && byte != 0) buffer_.append(data[i]);
  }
  qsizetype newline;
  while ((newline = buffer_.indexOf('\n')) >= 0) {
    const auto line = QString::fromLatin1(buffer_.left(newline));
    buffer_.remove(0, newline + 1);
    handleLine(line);
  }
  if (buffer_.size() > 4096) buffer_.clear();
  // Login prompts ("login: ", "Please enter your call: ") end without a newline.
  if (!loginSent_) {
    const auto pending = QString::fromLatin1(buffer_).trimmed().toLower();
    if (pending.endsWith(':') && (pending.contains(QStringLiteral("login")) || pending.contains(QStringLiteral("call")))) {
      buffer_.clear();
      sendLogin();
    }
  }
}

void DxCluster::handleLine(const QString& line) {
  if (!loginSent_) {
    const auto lower = line.trimmed().toLower();
    if (lower.endsWith(':') && (lower.contains(QStringLiteral("login")) || lower.contains(QStringLiteral("call")))) {
      sendLogin();
      return;
    }
  }
  if (auto spot = parseSpotLine(line, QDateTime::currentDateTimeUtc())) {
    addSpot(std::move(*spot));
  }
}

std::optional<DxCluster::Spot> DxCluster::parseSpotLine(const QString& line, const QDateTime& now) {
  static const QRegularExpression pattern(
      QStringLiteral(R"(^\s*DX de\s+([A-Za-z0-9/#\-]+):?\s*(\d{2,}(?:\.\d+)?)\s+([A-Za-z0-9/]+)\s*(.*?)\s*(\d{4})Z)"),
      QRegularExpression::CaseInsensitiveOption);
  const auto match = pattern.match(line);
  if (!match.hasMatch()) return std::nullopt;
  bool ok = false;
  const auto khz = match.captured(2).toDouble(&ok);
  // 1.8 MHz to 450 MHz covers HF, 6 m, 2 m and 70 cm spots.
  if (!ok || khz < 1800.0 || khz > 450'000.0) return std::nullopt;
  const auto call = match.captured(3).toUpper();
  if (!call.contains(QRegularExpression(QStringLiteral("[0-9]"))) ||
      !call.contains(QRegularExpression(QStringLiteral("[A-Z]")))) return std::nullopt;
  Spot spot;
  spot.spotter = match.captured(1).toUpper();
  spot.hz = std::round(khz * 1000.0);
  spot.call = call;
  spot.comment = match.captured(4).simplified();
  spot.heard = now;
  return spot;
}

void DxCluster::addSpot(Spot spot) {
  // A re-spot of the same station near the same frequency replaces the old one.
  spots_.erase(std::remove_if(spots_.begin(), spots_.end(), [&spot](const Spot& old) {
                 return old.call == spot.call && std::abs(old.hz - spot.hz) <= 3000.0;
               }), spots_.end());
  spots_.push_back(std::move(spot));
  prune(std::max(spots_.back().heard, QDateTime::currentDateTimeUtc()));
  emit spotsChanged();
}

void DxCluster::prune(const QDateTime& now) {
  const auto cutoff = now.addSecs(-60LL * maxAgeMinutes);
  spots_.erase(std::remove_if(spots_.begin(), spots_.end(),
                              [&cutoff](const Spot& s) { return s.heard < cutoff; }),
               spots_.end());
  if (spots_.size() > maxSpots) spots_.erase(spots_.begin(), spots_.begin() + (spots_.size() - maxSpots));
}

QVector<DxCluster::Spot> DxCluster::spotsBetween(double lowHz, double highHz, const QDateTime& now) const {
  const auto cutoff = now.addSecs(-60LL * maxAgeMinutes);
  QVector<Spot> result;
  // Newest last in spots_, so walk backwards and keep the first per call.
  for (auto it = spots_.crbegin(); it != spots_.crend(); ++it) {
    if (it->hz < lowHz || it->hz > highHz || it->heard < cutoff) continue;
    const bool seen = std::any_of(result.begin(), result.end(),
                                  [&it](const Spot& s) { return s.call == it->call; });
    if (!seen) result.push_back(*it);
  }
  return result;
}

void DxCluster::setStatus(const QString& status) {
  if (status_ == status) return;
  status_ = status;
  emit statusChanged();
}
