// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

// Download-on-demand neural CW model files, pinned by size and SHA-256.
// Files are verified before every use and replaced only after verification.
class CwModelAssets final : public QObject {
  Q_OBJECT
 public:
  struct Asset {
    QString name;
    QString url;
    qint64 bytes{};
    QByteArray sha256;  // lowercase hex
  };

  CwModelAssets(QString directory, QVector<Asset> assets, QObject* parent = nullptr);
  ~CwModelAssets() override;

  // The models AetherSDR pins for each neural backend.
  static QVector<Asset> manifestFor(const QString& backendKey);
  // Per-backend model directory under the application data location.
  static QString directoryFor(const QString& backendKey);

  [[nodiscard]] QString directory() const { return directory_; }
  // Starts verification and any downloads; emits ready() or failed().
  void ensure();
  void cancel();
  [[nodiscard]] bool busy() const { return reply_ != nullptr; }

 signals:
  void checking();
  void progress(qint64 received, qint64 total);
  void ready();
  void failed(const QString& reason);

 private:
  [[nodiscard]] bool verified(const Asset& asset) const;
  void next();
  void finishDownload();

  QString directory_;
  QVector<Asset> assets_;
  QNetworkAccessManager* network_{};
  QPointer<QNetworkReply> reply_;
  std::unique_ptr<QFile> part_;
  int index_{0};
  qint64 completedBytes_{0};
  qint64 totalBytes_{0};
};
