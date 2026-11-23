// SPDX-License-Identifier: GPL-3.0-or-later
#include "RttyKeyerTransmitter.hpp"

#include "shdigi/radios/k4/K4RoutePlan.hpp"
#include "shdigi/rtty/RttyModulator.hpp"

#include <QStringList>

#include <algorithm>
#include <cmath>

RttyKeyerTransmitter::RttyKeyerTransmitter(QObject* parent) : QObject(parent) {
  timer_.setSingleShot(true);
  timer_.setTimerType(Qt::PreciseTimer);
  connect(&timer_, &QTimer::timeout, this, &RttyKeyerTransmitter::pump);
  clock_.start();
}

void RttyKeyerTransmitter::setKeyer(shdigi::IRadioRttyKeyer* keyer) {
  if (keyer == keyer_) return;
  queue_.clear();
  timer_.stop();
  keyer_ = keyer;
  configuredBaud_ = 0;
  busyUntilMs_ = 0;
  keyed_ = false;
  if (sending_) {
    sending_ = false;
    emit sendingChanged();
  }
}

QString RttyKeyerTransmitter::keyerText(const QString& text) {
  const auto prepared = QString::fromStdString(shdigi::rtty::prepareRttyText(text.toStdString()));
  QString out;
  for (const QChar c : prepared) {
    const QChar next = (c == QLatin1Char('\r') || c == QLatin1Char('\n')) ? QLatin1Char(' ') : c;
    if (next == QLatin1Char(' ')) {
      if (!out.isEmpty() && !out.endsWith(QLatin1Char(' '))) out += next;
      continue;
    }
    if (shdigi::k4::rttyTextAllowed(QString(next).toStdString())) out += next;
  }
  return out.trimmed();
}

bool RttyKeyerTransmitter::send(const QString& text, const double baud, QString& error) {
  if (!keyer_ || !keyer_->rttyKeyerReady()) {
    error = tr("The radio's RTTY encoder is not ready.");
    return false;
  }
  const auto clean = keyerText(text);
  if (clean.isEmpty()) {
    error = tr("Nothing to send.");
    return false;
  }
  if (std::abs(baud - configuredBaud_) > 0.01) {
    if (!keyer_->setRttyBaud(baud)) {
      error = tr("The radio sends RTTY at 45 or 75 baud only.");
      return false;
    }
    configuredBaud_ = baud;
  }
  baud_ = baud;
  // Text queued behind unsent text continues it after a space.
  if (!queue_.empty() && queue_.back().size() < kChunk) queue_.back() += QLatin1Char(' ');
  // Split at spaces into chunks the keyer accepts; a chunk keeps the space
  // that follows it so words stay apart across chunks.
  QString rest = clean;
  while (!rest.isEmpty()) {
    if (rest.size() <= kChunk) { queue_.push_back(rest); break; }
    const int cut = rest.lastIndexOf(QLatin1Char(' '), kChunk - 1);
    if (cut <= 0) {
      queue_.push_back(rest.left(kChunk));
      rest = rest.mid(kChunk);
    } else {
      queue_.push_back(rest.left(cut + 1));
      rest = rest.mid(cut + 1);
    }
  }
  if (!sending_) {
    sending_ = true;
    emit sendingChanged();
  }
  if (!timer_.isActive()) pump();
  return true;
}

void RttyKeyerTransmitter::pump() {
  const qint64 now = clock_.elapsed();
  if (queue_.empty()) {
    if (now < busyUntilMs_ + kReceiveMarginMs) {
      timer_.start(static_cast<int>(busyUntilMs_ + kReceiveMarginMs - now));
      return;
    }
    // The EOT should have returned the radio to receive; make sure.
    if (keyer_ && keyed_) keyer_->endRttyTransmit();
    keyed_ = false;
    finish();
    return;
  }
  const qint64 readyAt = busyUntilMs_ - kBufferLeadMs;
  if (busyUntilMs_ > 0 && now < readyAt) {
    timer_.start(static_cast<int>(readyAt - now));
    return;
  }
  QString chunk = queue_.front();
  queue_.pop_front();
  const bool last = queue_.empty();
  if (last) chunk = chunk.trimmed() + QLatin1Char('|');
  if (!keyer_ || !keyer_->sendRttyText(chunk.toStdString())) {
    const QString reason = tr("The radio stopped accepting RTTY text.");
    stop();
    emit failed(reason);
    return;
  }
  const auto spoken = last ? chunk.chopped(1) : chunk;
  double seconds = shdigi::rtty::rttyTextSeconds(spoken.toStdString(), baud_);
  if (busyUntilMs_ <= now) seconds += kLeadSeconds;  // the radio keys up first
  busyUntilMs_ = std::max(now, busyUntilMs_) + static_cast<qint64>(std::ceil(seconds * 1000.0));
  keyed_ = true;
  emit chunkSent(spoken);
  pump();
}

void RttyKeyerTransmitter::stop() {
  const bool wasActive = sending_ || !queue_.empty() || keyed_;
  queue_.clear();
  timer_.stop();
  busyUntilMs_ = 0;
  if (keyer_ && wasActive) keyer_->stopRtty();
  keyed_ = false;
  finish();
}

void RttyKeyerTransmitter::finish() {
  busyUntilMs_ = 0;
  if (!sending_) return;
  sending_ = false;
  emit sendingChanged();
}
