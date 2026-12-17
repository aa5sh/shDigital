// SPDX-License-Identifier: GPL-3.0-or-later
#include "StationStore.hpp"
#include "SecretStore.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QSqlQuery>
#include <QTimer>
#include <QXmlStreamReader>
#include <cmath>
#include <algorithm>
#include <utility>

namespace {
struct QrzResponse {
  QString key;
  QString error;
  bool subscriptionRequired = false;
  bool found = false;
  QVariantMap fields;
};

const QRegularExpression& maidenhead() {
  static const QRegularExpression pattern("^[A-R]{2}[0-9]{2}(?:[A-X]{2})?$");
  return pattern;
}

bool readResponse(const QByteArray& body, QrzResponse& response) {
  QXmlStreamReader xml(body);
  if (!xml.readNextStartElement() || xml.name() != QLatin1String("QRZDatabase"))
    return false;

  static const QSet<QString> wanted{"call", "fname", "name", "nickname", "addr1", "addr2",
      "state", "zip", "country", "dxcc", "lat", "lon", "grid", "county", "email", "url",
      "cqzone", "ituzone", "iota", "qslmgr"};
  QHash<QString, QString> station;
  while (xml.readNextStartElement()) {
    if (xml.name() == QLatin1String("Session")) {
      while (xml.readNextStartElement()) {
        if (xml.name() == QLatin1String("Key")) response.key = xml.readElementText().trimmed();
        else if (xml.name() == QLatin1String("Error")) response.error = xml.readElementText();
        else if (xml.name() == QLatin1String("Message"))
          response.subscriptionRequired = xml.readElementText().contains("subscription", Qt::CaseInsensitive);
        else xml.skipCurrentElement();
      }
    } else if (xml.name() == QLatin1String("Callsign")) {
      while (xml.readNextStartElement()) {
        const auto field = xml.name().toString();
        if (wanted.contains(field)) station[field] = xml.readElementText().simplified();
        else xml.skipCurrentElement();
      }
    } else {
      xml.skipCurrentElement();
    }
  }
  while (!xml.atEnd()) xml.readNext();
  if (xml.hasError()) return false;

  response.found = !station.value("call").isEmpty();
  auto& f = response.fields;
  auto put = [&f](const char* key, const QString& value) { if (!value.isEmpty()) f[key] = value; };
  put("name", (station.value("fname") + ' ' + station.value("name")).simplified());
  put("email", station.value("email"));
  put("web", station.value("url"));
  put("qslVia", station.value("qslmgr"));
  put("qth", station.value("addr2"));
  put("state", station.value("state").toUpper());
  put("county", station.value("county"));
  put("iota", station.value("iota").toUpper());
  put("country", station.value("country"));
  QStringList address;
  if (!station.value("addr1").isEmpty()) address << station.value("addr1");
  auto locality = station.value("addr2");
  if (!station.value("state").isEmpty())
    locality += (locality.isEmpty() ? "" : ", ") + station.value("state").toUpper();
  if (!station.value("zip").isEmpty())
    locality += (locality.isEmpty() ? "" : " ") + station.value("zip");
  if (!locality.isEmpty()) address << locality;
  if (!station.value("country").isEmpty()) address << station.value("country");
  if (!address.isEmpty()) f["address"] = address.join("\r\n");
  auto positive = [&](const char* key, const char* source, int maximum) {
    const int value = station.value(source).toInt();
    if (value > 0 && value <= maximum) f[key] = value;
  };
  positive("dxcc", "dxcc", 999);
  positive("cqz", "cqzone", 40);
  positive("ituz", "ituzone", 90);
  bool latOk = false, lonOk = false;
  const double lat = station.value("lat").toDouble(&latOk);
  const double lon = station.value("lon").toDouble(&lonOk);
  if (latOk && lonOk && std::abs(lat) <= 90 && std::abs(lon) <= 180 && (lat != 0 || lon != 0)) {
    f["lat"] = lat;
    f["lon"] = lon;
  }
  const auto grid = station.value("grid").toUpper();
  if (maidenhead().match(grid).hasMatch()) f["grid"] = grid;
  return true;
}
}

const QStringList& StationStore::qrzFields() {
  static const QStringList fields{"name", "email", "web", "qslVia", "qth", "address", "state",
      "county", "iota", "lat", "lon", "cqz", "ituz", "grid"};
  return fields;
}

bool StationStore::configureQrz(bool enabled, const QString& username, const QString& password) {
  const auto user = username.trimmed();
  auto secret = password;
  if (!enabled) secret.clear();
  else if (secret.isEmpty() && user == qrzUsername_) secret = qrzPassword_;
  if (enabled && (user.isEmpty() || secret.isEmpty())) {
    setQrzStatus("Enter your QRZ username and password to enable lookup.");
    return false;
  }
  if (user == qrzUsername_ && secret == qrzPassword_) return true;

  qrzUsername_ = user;
  qrzPassword_ = secret;
  QSettings().setValue("qrz/username", user);
  const bool saved = secret.isEmpty() ? (static_cast<void>(SecretStore::remove(qrzPasswordKey())), true)
                                       : SecretStore::write(qrzPasswordKey(), secret);
  qrzKey_.clear();
  qrzJobs_.clear();
  if (auto* reply = std::exchange(qrzReply_, nullptr)) reply->abort();
  const auto pending = qrzPendingBroadcasts_;
  for (const auto& key : pending) broadcastPendingQso(key);
  setQrzStatus(!enabled ? "QRZ lookups disabled." : saved ? "QRZ lookups enabled."
      : "QRZ lookups enabled for this session; the password could not be saved to the system keychain.");
  emit qrzSettingsChanged();
  return true;
}

void StationStore::queueQrz(const QVariantMap& entry) {
  // Only newly logged QSOs are looked up; they are broadcast once enriched.
  if (!qrzEnabled()) {
    emit qsoReadyForBroadcast(entry);
    return;
  }
  const QrzJob job{entry.value("eventKey").toString(), entry.value("call").toString()};
  qrzPendingBroadcasts_.insert(job.key);
  const bool queued = std::any_of(qrzJobs_.cbegin(), qrzJobs_.cend(),
      [&job](const QrzJob& other) { return other.key == job.key && other.call == job.call; });
  if (!queued) qrzJobs_.enqueue(job);
  if (!qrzReply_) requestQrz();
}

void StationStore::requestQrz(bool retry) {
  if (qrzJobs_.isEmpty() || qrzReply_) return;
  const auto job = qrzJobs_.head();
  const bool login = qrzKey_.isEmpty();
  const auto encode = [](const QString& text) { return QUrl::toPercentEncoding(text); };
  const QByteArray form = login
      ? "username=" + encode(qrzUsername_) + "&password=" + encode(qrzPassword_) + "&agent=shDigital"
      : "s=" + encode(qrzKey_) + "&callsign=" + encode(job.call);
  QNetworkRequest request(QUrl("https://xmldata.qrz.com/xml/1.34/"));
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  auto* reply = qrzNetwork_->post(request, form);
  qrzReply_ = reply;
  QTimer::singleShot(5000, reply, [reply] { if (reply->isRunning()) reply->abort(); });
  connect(reply, &QNetworkReply::finished, this, [this, reply, job, login, retry] {
    reply->deleteLater();
    if (reply != qrzReply_) return;
    const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
      finishQrz("QRZ request failed for " + job.call + ".");
      return;
    }
    QrzResponse response;
    if (!readResponse(reply->readAll(), response)) {
      finishQrz("Invalid QRZ response for " + job.call + ".");
      return;
    }
    qrzKey_ = response.key;
    if (login) {
      if (!response.error.isEmpty() || qrzKey_.isEmpty()) {
        qrzKey_.clear();
        finishQrz("QRZ login failed. Check your username and password.");
      } else {
        qrzReply_ = nullptr;
        requestQrz(retry);
      }
    } else if (response.found && response.error.isEmpty()) {
      auto result = applyQrz(job, response.fields);
      if (response.subscriptionRequired) result += " An XML subscription may be required for full details.";
      if (reply == qrzReply_) finishQrz(result);
    } else if (response.error.contains("not found", Qt::CaseInsensitive)) {
      finishQrz("QRZ has no record for " + job.call + ".");
    } else if (qrzKey_.isEmpty() && !retry) {
      qrzReply_ = nullptr;
      requestQrz(true);
    } else {
      finishQrz("QRZ lookup failed for " + job.call + ".");
    }
  });
  setQrzStatus("Looking up " + job.call + " on QRZ…");
}

QString StationStore::applyQrz(const QrzJob& job, const QVariantMap& fields) {
  QSqlQuery query(db_);
  query.prepare("SELECT data FROM qsos WHERE event_key=? AND call=?");
  query.addBindValue(job.key);
  query.addBindValue(job.call);
  if (!query.exec()) return "Could not read QSO for QRZ lookup.";
  if (!query.next()) return "QSO changed before the QRZ lookup finished.";
  auto data = QJsonDocument::fromJson(query.value(0).toByteArray()).object();
  query.finish();
  bool changed = false;
  auto fill = [&](const QString& key) {
    const auto value = fields.value(key);
    if (!value.isValid() || value.toString().isEmpty()) return;
    if (data.contains(key) && !data.value(key).toVariant().toString().trimmed().isEmpty()) return;
    data[key] = QJsonValue::fromVariant(value);
    changed = true;
  };
  // Personal details apply wherever the station operates.
  for (const auto* key : {"name", "email", "web", "qslVia"}) fill(key);
  // QRZ location data describes the home station. Apply it only when the QSO
  // does not indicate a different location: no portable designator, the same
  // DXCC entity, and an on-air grid inside the QRZ grid.
  const auto loggedGrid = data.value("grid").toString().toUpper();
  const auto qrzGrid = fields.value("grid").toString();
  const int loggedDxcc = data.value("dxcc").toInt();
  const int qrzDxcc = fields.value("dxcc").toInt();
  const bool atHome = !job.call.contains('/') &&
      (!loggedDxcc || !qrzDxcc || loggedDxcc == qrzDxcc) &&
      (loggedGrid.isEmpty() || qrzGrid.isEmpty() || qrzGrid.startsWith(loggedGrid.left(4)));
  if (atHome) {
    for (const auto* key : {"qth", "address", "state", "county", "iota", "lat", "lon", "cqz", "ituz"})
      fill(key);
    // Refine a 4-character on-air grid with the 6-character QRZ grid.
    if (qrzGrid.size() > loggedGrid.size()) { data["grid"] = qrzGrid; changed = true; }
    if (!loggedDxcc && qrzDxcc) { data["dxcc"] = qrzDxcc; changed = true; }
    fill("country");
  }
  if (!changed) return "QRZ returned no additional details for " + job.call + ".";

  query.prepare("UPDATE qsos SET data=? WHERE event_key=? AND call=?");
  query.addBindValue(QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact)));
  query.addBindValue(job.key);
  query.addBindValue(job.call);
  if (!query.exec()) return "Could not save QRZ details for " + job.call + ".";
  // Only adds an entity or refines a grid.
  noteWorked(data.toVariantMap());
  emit logChanged();
  return "Saved QRZ details for " + job.call + ".";
}

void StationStore::finishQrz(const QString& status) {
  qrzReply_ = nullptr;
  const auto key = qrzJobs_.dequeue().key;
  const bool queued = std::any_of(qrzJobs_.cbegin(), qrzJobs_.cend(),
      [&key](const QrzJob& job) { return job.key == key; });
  if (!queued) broadcastPendingQso(key);
  setQrzStatus(status);
  requestQrz();
}

void StationStore::broadcastPendingQso(const QString& key) {
  if (!qrzPendingBroadcasts_.remove(key)) return;
  QSqlQuery query(db_);
  query.prepare("SELECT data FROM qsos WHERE event_key=?");
  query.addBindValue(key);
  if (query.exec() && query.next())
    emit qsoReadyForBroadcast(QJsonDocument::fromJson(query.value(0).toByteArray()).object().toVariantMap());
}

void StationStore::setQrzStatus(const QString& status) {
  qrzStatus_ = status;
  emit qrzStatusChanged();
}
