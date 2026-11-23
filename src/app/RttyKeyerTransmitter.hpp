// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioSession.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <deque>

// Paces RTTY text into a radio's own FSK encoder (K4 "KY" in FSK D). Text is
// split into 60-character chunks at spaces; the next chunk goes to the radio
// a second before the previous one should finish, estimated from the Baudot
// code count at the baud rate. The last chunk ends with EOT ("|") so the
// radio returns to receive; RX is sent as well once the text should be done.
class RttyKeyerTransmitter final : public QObject {
  Q_OBJECT
 public:
  explicit RttyKeyerTransmitter(QObject* parent = nullptr);

  void setKeyer(shdigi::IRadioRttyKeyer* keyer);
  [[nodiscard]] shdigi::IRadioRttyKeyer* keyer() const { return keyer_; }

  // Text for the keyer: upper case, no line breaks, only characters the
  // keyer accepts (others are dropped). Empty when nothing is sendable.
  [[nodiscard]] static QString keyerText(const QString& text);
  // Queues text (see keyerText) behind anything still being sent.
  bool send(const QString& text, double baud, QString& error);
  void stop();

  [[nodiscard]] bool sending() const { return sending_; }

  static constexpr int kChunk = 59;          // leaves room for EOT
  static constexpr int kBufferLeadMs = 1000;
  static constexpr int kReceiveMarginMs = 1500;
  static constexpr double kLeadSeconds = 0.5;  // radio's mark before the text

 signals:
  void sendingChanged();
  void chunkSent(const QString& text);
  void failed(const QString& reason);

 private:
  void pump();
  void finish();

  shdigi::IRadioRttyKeyer* keyer_{};
  std::deque<QString> queue_;
  QTimer timer_;
  QElapsedTimer clock_;
  qint64 busyUntilMs_{0};
  double baud_{45.45};
  double configuredBaud_{0};
  bool sending_{false};
  bool keyed_{false};  // text handed to the radio since the last EOT
};
