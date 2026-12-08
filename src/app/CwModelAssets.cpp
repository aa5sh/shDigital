// SPDX-License-Identifier: GPL-3.0-or-later
#include "CwModelAssets.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

namespace {

// e04/deepcw-engine's only model revision; the URL is pinned to its commit.
constexpr auto kDeepCwCommit = "9185d5da7d2344393d4e28352cd66c21ed83cad6";
// N9BC's DeepFist release used by AetherSDR, pinned to the same hashes.
constexpr auto kDeepFistRelease = "https://github.com/n9bc/DeepFist/releases/download/exp27_bt-champion/";
constexpr auto kDeepFistLicenseCommit = "930bd3cea7d9bf19fd45413acc9064b54c722871";

}  // namespace

QVector<CwModelAssets::Asset> CwModelAssets::manifestFor(const QString& backendKey) {
  if (backendKey == QStringLiteral("deepcw")) {
    return {{QStringLiteral("model.onnx"),
             QStringLiteral("https://raw.githubusercontent.com/e04/deepcw-engine/%1/model.onnx")
                 .arg(QLatin1String(kDeepCwCommit)),
             15'139'839, "ef120799457bca042d4690944f0faf93268eb4654e7f50f28784ad63bdc1fe02"}};
  }
  if (backendKey == QStringLiteral("deepfist")) {
    const QString base = QString::fromLatin1(kDeepFistRelease);
    return {{QStringLiteral("deepfist.onnx"), base + QStringLiteral("deepfist.onnx"), 13'051'998,
             "6d2d4e3d66f9001d15e21a1b38b79150eae19ead86a310202900ee69d672b94d"},
            {QStringLiteral("deepfist.onnx.json"), base + QStringLiteral("deepfist.onnx.json"), 1'257,
             "840ceb8dba9d46d04495547a8a3789968b1acd2f8ac3a3a5c631f84008ac2217"},
            {QStringLiteral("LICENSE"),
             QStringLiteral("https://raw.githubusercontent.com/n9bc/DeepFist/%1/LICENSE")
                 .arg(QLatin1String(kDeepFistLicenseCommit)),
             35'927, "d8dcabd2c59c9e96be89f094a94474685e3fcd5ee8c4304ae7fbbf6c722df6ab"}};
  }
  return {};
}

QString CwModelAssets::directoryFor(const QString& backendKey) {
  const QString root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                       QStringLiteral("/models/");
  if (backendKey == QStringLiteral("deepcw")) return root + QStringLiteral("deepcw-9185d5da");
  if (backendKey == QStringLiteral("deepfist")) return root + QStringLiteral("deepfist-exp27");
  return {};
}

CwModelAssets::CwModelAssets(QString directory, QVector<Asset> assets, QObject* parent)
    : QObject(parent), directory_(std::move(directory)), assets_(std::move(assets)),
      network_(new QNetworkAccessManager(this)) {}

CwModelAssets::~CwModelAssets() { cancel(); }

bool CwModelAssets::busy() const { return !reply_.isNull(); }

bool CwModelAssets::verified(const Asset& asset) const {
  QFile file(QDir(directory_).filePath(asset.name));
  if (file.size() != asset.bytes || !file.open(QIODevice::ReadOnly)) return false;
  QCryptographicHash hash(QCryptographicHash::Sha256);
  return hash.addData(&file) && hash.result().toHex() == asset.sha256;
}

void CwModelAssets::ensure() {
  if (busy()) return;
  emit checking();
  if (!QDir().mkpath(directory_)) {
    emit failed(tr("Cannot create %1").arg(directory_));
    return;
  }
  index_ = 0;
  completedBytes_ = 0;
  totalBytes_ = 0;
  for (const auto& asset : assets_)
    if (!verified(asset)) totalBytes_ += asset.bytes;
  next();
}

void CwModelAssets::cancel() {
  if (reply_) {
    reply_->disconnect(this);
    reply_->abort();
    reply_->deleteLater();
    reply_ = nullptr;
  }
  if (part_) {
    part_->remove();
    part_.reset();
  }
}

void CwModelAssets::next() {
  while (index_ < assets_.size() && verified(assets_[index_])) ++index_;
  if (index_ >= assets_.size()) {
    emit ready();
    return;
  }
  const Asset& asset = assets_[index_];
  part_ = std::make_unique<QFile>(QDir(directory_).filePath(asset.name + QStringLiteral(".part")));
  if (!part_->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    part_.reset();
    emit failed(tr("Cannot write %1").arg(asset.name));
    return;
  }
  QNetworkRequest request{QUrl(asset.url)};
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("shDigital/" SHDIGI_VERSION));
  reply_ = network_->get(request);
  connect(reply_, &QNetworkReply::readyRead, this, [this] {
    if (!reply_ || !part_) return;
    const QByteArray chunk = reply_->readAll();
    const Asset& current = assets_[index_];
    if (part_->size() + chunk.size() > current.bytes) {
      cancel();
      emit failed(tr("%1 is larger than expected").arg(current.name));
      return;
    }
    part_->write(chunk);
    emit progress(completedBytes_ + part_->size(), totalBytes_);
  });
  connect(reply_, &QNetworkReply::finished, this, &CwModelAssets::finishDownload);
}

void CwModelAssets::finishDownload() {
  if (!reply_ || !part_) return;
  QNetworkReply* reply = reply_;
  reply_ = nullptr;
  reply->deleteLater();
  const Asset asset = assets_[index_];
  if (reply->error() != QNetworkReply::NoError) {
    part_->remove();
    part_.reset();
    emit failed(tr("Download of %1 failed: %2").arg(asset.name, reply->errorString()));
    return;
  }
  part_->write(reply->readAll());
  part_->close();
  const QString partPath = part_->fileName();
  part_.reset();
  const QString finalPath = QDir(directory_).filePath(asset.name);
  QFile::remove(finalPath);
  if (!QFile::rename(partPath, finalPath)) {
    QFile::remove(partPath);
    emit failed(tr("Cannot install %1").arg(asset.name));
    return;
  }
  if (!verified(asset)) {
    QFile::remove(finalPath);
    emit failed(tr("%1 failed its checksum").arg(asset.name));
    return;
  }
  completedBytes_ += asset.bytes;
  ++index_;
  next();
}
