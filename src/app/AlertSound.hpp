// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QBuffer>
#include <QObject>

#include <memory>

class QAudioSink;

// Short two-tone alert on the computer's default output device.
class AlertSound final : public QObject {
  Q_OBJECT
 public:
  explicit AlertSound(QObject* parent = nullptr);
  ~AlertSound() override;
  // radioOutputId is the base64 device id the radio profile transmits on; the
  // alert never plays on that device so it cannot be sent over the air.
  bool play(const QString& radioOutputId);
 private:
  std::unique_ptr<QAudioSink> sink_;
  QBuffer buffer_;
  QByteArray pcm_;
};
