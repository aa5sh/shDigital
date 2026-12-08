// SPDX-License-Identifier: GPL-3.0-or-later
#include "LotwUsers.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>

#include <thread>

LotwUsers::LotwUsers(QObject* parent, QNetworkAccessManager* network)
    : QObject(parent), network_(network ? network : new QNetworkAccessManager(this)) {}

QString LotwUsers::cachePath() const {
  return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
         QStringLiteral("/lotw-user-activity.csv");
}

QHash<QString, QDate> LotwUsers::parse(const QByteArray& csv) {
  QHash<QString, QDate> users;
  users.reserve(200'000);
  qsizetype start = 0;
  while (start < csv.size()) {
    auto end = csv.indexOf('\n', start);
    if (end < 0) end = csv.size();
    const auto line = QByteArrayView(csv).sliced(start, end - start).trimmed();
    start = end + 1;
    const auto comma = line.indexOf(',');
    if (comma <= 0 || line.size() < comma + 11) continue;
    const auto date = QDate::fromString(QString::fromLatin1(line.sliced(comma + 1, 10)), Qt::ISODate);
    if (!date.isValid()) continue;
    users.insert(QString::fromLatin1(line.first(comma)).toUpper(), date);
  }
  return users;
}

bool LotwUsers::active(const QString& call, const QDate& today) const {
  auto key = call.toUpper();
  key.remove('<').remove('>');
  auto found = users_.constFind(key);
  // Portable designators: fall back to the base call.
  if (found == users_.cend() && key.contains('/')) {
    QString base;
    for (const auto& part : key.split('/'))
      if (part.size() > base.size()) base = part;
    found = users_.constFind(base);
  }
  return found != users_.cend() && found->daysTo(today) <= 365;
}

void LotwUsers::install(QHash<QString, QDate> users) {
  users_ = std::move(users);
  status_ = QStringLiteral("LoTW users: %1 callsigns").arg(users_.size());
  emit changed();
}

bool LotwUsers::load(const QByteArray& csv) {
  auto users = parse(csv);
  if (users.isEmpty()) return false;
  install(std::move(users));
  return true;
}

void LotwUsers::updateIfNeeded() {
  const QFileInfo cached(cachePath());
  if (cached.exists() && users_.isEmpty()) {
    // Parse the cached list off the UI thread; it holds ~150k lines.
    QPointer<LotwUsers> self(this);
    std::thread([self, path = cachePath()] {
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly)) return;
      auto users = parse(file.readAll());
      QMetaObject::invokeMethod(qApp, [self, users = std::move(users)]() mutable {
        if (self && !users.isEmpty()) self->install(std::move(users));
      }, Qt::QueuedConnection);
    }).detach();
  }
  if (!cached.exists() || cached.lastModified().daysTo(QDateTime::currentDateTime()) >= 7) update();
}

void LotwUsers::update() {
  if (updating_) return;
  updating_ = true;
  QNetworkRequest request(QUrl(QStringLiteral("https://lotw.arrl.org/lotw-user-activity.csv")));
  request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("shDigital/" SHDIGI_VERSION " LoTW user list"));
  auto* reply = network_->get(request);
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    reply->deleteLater();
    updating_ = false;
    if (reply->error() != QNetworkReply::NoError) {
      status_ = QStringLiteral("LoTW user list download failed: %1").arg(reply->errorString());
      emit changed();
      return;
    }
    const auto data = reply->readAll();
    if (!load(data)) {
      status_ = QStringLiteral("LoTW user list download was not valid CSV");
      emit changed();
      return;
    }
    QDir().mkpath(QFileInfo(cachePath()).absolutePath());
    QSaveFile file(cachePath());
    if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) static_cast<void>(file.commit());
  });
}
