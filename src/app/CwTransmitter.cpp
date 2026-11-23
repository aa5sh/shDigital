// SPDX-License-Identifier: GPL-3.0-or-later
#include "CwTransmitter.hpp"

#include <algorithm>
#include <cmath>

CwTransmitter::CwTransmitter(QObject* parent) : QObject(parent) {
  timer_.setSingleShot(true);
  timer_.setTimerType(Qt::PreciseTimer);
  connect(&timer_, &QTimer::timeout, this, &CwTransmitter::pump);
  clock_.start();
}

void CwTransmitter::setKeyer(shdigi::IRadioCwKeyer* keyer) {
  if (keyer == keyer_) return;
  queue_.clear();
  timer_.stop();
  keyer_ = keyer;
  speed_ = -1;
  busyUntilMs_ = 0;
  if (sending_) {
    sending_ = false;
    emit sendingChanged();
  }
}

QString CwTransmitter::pendingText() const {
  QStringList parts;
  for (const auto& pending : queue_) parts << pending.encoded;
  return parts.join(QLatin1Char(' '));
}

bool CwTransmitter::send(const QString& normalized, const int wpm, QString& error) {
  if (!keyer_ || !keyer_->cwKeyerReady()) {
    error = tr("The radio's CW keyer is not ready.");
    return false;
  }
  const auto dialect = keyer_->cwDialect();
  const auto limits = shdigi::cwKeyerLimits(dialect);
  const int speed = std::clamp(wpm, limits.minWpm, limits.maxWpm);
  const auto chunks = shdigi::prepareCwChunks(normalized.toStdString(), dialect, speed);
  if (chunks.empty()) {
    error = tr("Nothing to send.");
    return false;
  }
  if (speed != speed_) {
    if (!keyer_->setCwSpeed(speed)) {
      error = tr("The radio refused the keyer speed.");
      return false;
    }
    speed_ = speed;
  }
  for (const auto& chunk : chunks)
    queue_.push_back({QString::fromStdString(chunk.encoded), chunk.seconds});
  if (!sending_) {
    sending_ = true;
    emit sendingChanged();
  }
  if (!timer_.isActive()) pump();
  return true;
}

void CwTransmitter::pump() {
  const qint64 now = clock_.elapsed();
  const bool buffers = keyer_ && shdigi::cwKeyerLimits(keyer_->cwDialect()).radioBuffers;
  if (queue_.empty()) {
    if (now >= busyUntilMs_) finish();
    else timer_.start(static_cast<int>(busyUntilMs_ - now));
    return;
  }
  const qint64 readyAt = buffers ? busyUntilMs_ - kBufferLeadMs : busyUntilMs_ + kMemoryGapMs;
  if (busyUntilMs_ > 0 && now < readyAt) {
    timer_.start(static_cast<int>(readyAt - now));
    return;
  }
  const auto chunk = queue_.front();
  if (!keyer_ || !keyer_->sendCwText(chunk.encoded.toStdString())) {
    const QString reason = tr("The radio stopped accepting CW text.");
    stop();
    emit failed(reason);
    return;
  }
  queue_.pop_front();
  busyUntilMs_ = std::max(now, busyUntilMs_) + static_cast<qint64>(std::ceil(chunk.seconds * 1000.0));
  emit chunkSent(chunk.encoded);
  pump();
}

void CwTransmitter::stop() {
  const bool wasActive = sending_ || !queue_.empty();
  queue_.clear();
  timer_.stop();
  busyUntilMs_ = 0;
  if (keyer_ && wasActive) keyer_->stopCw();
  finish();
}

void CwTransmitter::finish() {
  busyUntilMs_ = 0;
  if (!sending_) return;
  sending_ = false;
  emit sendingChanged();
}
