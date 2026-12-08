// SPDX-License-Identifier: GPL-3.0-or-later
#include "SuperCheckPartial.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QSaveFile>
#include <QStandardPaths>

SuperCheckPartial::SuperCheckPartial(QObject* parent, QNetworkAccessManager* network)
    : QObject(parent), network_(network ? network : new QNetworkAccessManager(this)) {}

QString SuperCheckPartial::cachePath() const {
  return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
         QStringLiteral("/MASTER.SCP");
}

QSet<QString> SuperCheckPartial::parse(const QByteArray& scp) {
  QSet<QString> calls;
  calls.reserve(50'000);
  qsizetype start = 0;
  while (start < scp.size()) {
    auto end = scp.indexOf('\n', start);
    if (end < 0) end = scp.size();
    const auto line = QByteArrayView(scp).sliced(start, end - start).trimmed();
    start = end + 1;
    // Comments start with '#'; "!!Order" lines are file metadata.
    if (line.isEmpty() || line.front() == '#' || line.front() == '!' || line.size() > 15) continue;
    bool valid = true;
    for (const char c : line)
      if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/')) {
        valid = false;
        break;
      }
    if (valid) calls.insert(QString::fromLatin1(line).toUpper());
  }
  return calls;
}

bool SuperCheckPartial::contains(const QString& call) const {
  const auto key = call.trimmed().toUpper();
  if (key.isEmpty()) return false;
  if (calls_.contains(key)) return true;
  if (!key.contains(QLatin1Char('/'))) return false;
  // Portable designators: the longest part is the base call.
  QString base;
  for (const auto& part : key.split(QLatin1Char('/')))
    if (part.size() > base.size()) base = part;
  return calls_.contains(base);
}

bool SuperCheckPartial::load(const QByteArray& scp) {
  auto calls = parse(scp);
  // A real database lists tens of thousands of calls.
  if (calls.size() < 1000) return false;
  calls_ = std::move(calls);
  status_ = QStringLiteral("Super Check Partial: %1 callsigns").arg(calls_.size());
  emit changed();
  return true;
}

void SuperCheckPartial::updateIfNeeded() {
  const QFileInfo cached(cachePath());
  if (cached.exists() && calls_.isEmpty()) {
    QFile file(cachePath());
    if (file.open(QIODevice::ReadOnly)) static_cast<void>(load(file.readAll()));
  }
  if (!cached.exists() || cached.lastModified().daysTo(QDateTime::currentDateTime()) >= 7) update();
}

void SuperCheckPartial::update() {
  // Tests and offline builds can turn the download off.
  if (updating_ || qEnvironmentVariableIsSet("SHDIGI_NO_DOWNLOADS")) return;
  updating_ = true;
  QNetworkRequest request(QUrl(QStringLiteral("https://www.supercheckpartial.com/MASTER.SCP")));
  request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("shDigital/" SHDIGI_VERSION " SCP"));
  auto* reply = network_->get(request);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    reply->deleteLater();
    updating_ = false;
    if (reply->error() != QNetworkReply::NoError) {
      status_ = QStringLiteral("Super Check Partial download failed: %1").arg(reply->errorString());
      emit changed();
      return;
    }
    const auto data = reply->readAll();
    if (!load(data)) {
      status_ = QStringLiteral("Super Check Partial download was not a callsign list");
      emit changed();
      return;
    }
    QDir().mkpath(QFileInfo(cachePath()).absolutePath());
    QSaveFile file(cachePath());
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) static_cast<void>(file.commit());
  });
}
