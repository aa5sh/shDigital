// SPDX-License-Identifier: Apache-2.0
#include "StationStore.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QSqlQuery>
#include <QTimer>
#include <QXmlStreamReader>
#include <algorithm>
#include <utility>

namespace {
constexpr auto contactFields = {"name", "email", "qth", "grid"};

struct QrzResponse {
  QString key;
  QString error;
  bool subscriptionRequired = false;
  bool found = false;
  QVariantMap fields;
};

bool readResponse(const QByteArray& body, QrzResponse& response) {
  QXmlStreamReader xml(body);
  if (!xml.readNextStartElement() || xml.name() != QLatin1String("QRZDatabase"))
    return false;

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
        if (field == "call" || field == "fname" || field == "name" ||
            field == "email" || field == "addr2" || field == "grid")
          station[field] = xml.readElementText().simplified();
        else xml.skipCurrentElement();
      }
    } else {
      xml.skipCurrentElement();
    }
  }
  while (!xml.atEnd()) xml.readNext();
  if (xml.hasError()) return false;

  response.found = !station.value("call").isEmpty();
  response.fields = {{"name", (station.value("fname") + ' ' + station.value("name")).trimmed()},
                     {"email", station.value("email")}, {"qth", station.value("addr2")}};
  const auto grid = station.value("grid").toUpper();
  static const QRegularExpression maidenhead("^[A-R]{2}[0-9]{2}(?:[A-X]{2})?$");
  if (maidenhead.match(grid).hasMatch()) response.fields["grid"] = grid;
  return true;
}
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
  qrzKey_.clear();
  qrzJobs_.clear();
  if (auto* reply = std::exchange(qrzReply_, nullptr)) reply->abort();
  const auto pending = qrzPendingBroadcasts_;
  for (const auto& key : pending) broadcastPendingQso(key);
  setQrzStatus(enabled ? "QRZ lookups enabled for this session." : "QRZ lookups disabled.");
  emit qrzSettingsChanged();
  return true;
}

void StationStore::queueQrz(const QVariantMap& entry, bool broadcast) {
  const bool missing = std::any_of(contactFields.begin(), contactFields.end(),
      [&entry](const char* field) { return entry.value(field).toString().trimmed().isEmpty(); });
  if (!qrzEnabled() || !missing) {
    if (broadcast) emit qsoReadyForBroadcast(entry);
    return;
  }
  const QrzJob job{entry.value("eventKey").toString(), entry.value("call").toString()};
  if (broadcast) qrzPendingBroadcasts_.insert(job.key);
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
  for (const auto* field : contactFields) {
    const auto value = fields.value(field).toString();
    if (data.value(field).toString().trimmed().isEmpty() && !value.isEmpty()) {
      data[field] = value;
      changed = true;
    }
  }
  if (!changed) return "QRZ returned no additional details for " + job.call + ".";

  query.prepare("UPDATE qsos SET data=? WHERE event_key=? AND call=?");
  query.addBindValue(QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact)));
  query.addBindValue(job.key);
  query.addBindValue(job.call);
  if (!query.exec()) return "Could not save QRZ details for " + job.call + ".";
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
