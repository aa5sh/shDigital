// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioSession.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <deque>

// Paces CW text into a radio keyer. Text is split into keyer-sized chunks;
// each chunk is sent when the radio is ready for it, estimated from PARIS
// timing at the keyer speed. Radios that buffer (K4) receive the next chunk
// a second before the current one ends; the others after it has ended.
class CwTransmitter final : public QObject {
  Q_OBJECT
 public:
  explicit CwTransmitter(QObject* parent = nullptr);

  void setKeyer(shdigi::IRadioCwKeyer* keyer);
  [[nodiscard]] shdigi::IRadioCwKeyer* keyer() const { return keyer_; }

  // Queues normalized text (see shdigi::normalizeCwText) behind anything
  // still being sent. Returns false with a reason when the keyer refuses.
  bool send(const QString& normalized, int wpm, QString& error);
  // Stops the radio's keyer and drops queued text.
  void stop();

  [[nodiscard]] bool sending() const { return sending_; }
  // Text queued but not yet handed to the radio.
  [[nodiscard]] QString pendingText() const;

  // Time between chunk sends for keyers that play one chunk at a time.
  static constexpr int kMemoryGapMs = 250;
  // Lead time for buffering keyers.
  static constexpr int kBufferLeadMs = 1000;

 signals:
  void sendingChanged();
  void chunkSent(const QString& text);
  void failed(const QString& reason);

 private:
  void pump();
  void finish();

  struct Pending { QString encoded; double seconds; };
  shdigi::IRadioCwKeyer* keyer_{};
  std::deque<Pending> queue_;
  QTimer timer_;
  QElapsedTimer clock_;
  qint64 busyUntilMs_{0};  // estimated end of the text handed to the radio
  int speed_{-1};
  bool sending_{false};
};
