// SPDX-License-Identifier: GPL-3.0-or-later
// API guide: https://www.qrz.com/docs/logbook/QRZLogbookAPI.html
#include "QrzLogbook.hpp"
#include "SecretStore.hpp"
#include "StationStore.hpp"
#ifdef Q_OS_IOS
#include "IosShare.hpp"
#endif

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QSqlQuery>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

namespace {
enum UploadState { waitingToSend = 0, sent = 1, refusedByQrz = 2 };
constexpr int pageSize = 250;  // recommended by QRZ
constexpr int uploadTimeoutMs = 20'000;
constexpr int fetchTimeoutMs = 90'000;

// Problems with the key or the account, which no other QSO would get past.
bool accountProblem(const QrzLogbook::Response& response) {
  if (response.result() == "AUTH") return true;
  const auto reason = response.reason().toLower();
  return reason.contains("api key") || reason.contains("access key") ||
      reason.contains("subscription") || reason.contains("privilege");
}

QString accountText(const QrzLogbook::Response& response) {
  return QStringLiteral("QRZ refused the logbook key%1. Check the key and that your QRZ subscription is active.")
      .arg(response.reason().isEmpty() ? QString{} : " (" + response.reason() + ")");
}

QString count(qint64 value) { return QLocale().toString(value); }
}  // namespace

QrzLogbook::QrzLogbook(const QSqlDatabase& db, QNetworkAccessManager* network,
                       std::function<bool(const QString&)> held, QObject* parent)
    : QObject(parent), db_(db), network_(network), held_(std::move(held)) {
  const QSettings settings;
  // Ask the keychain only when a key was saved.
  if (settings.value("qrz/logbookKeySaved").toBool())
    key_ = SecretStore::read(apiKeyKey()).value_or(QString{});
  autoUpload_ = hasKey() && settings.value("qrz/logbookUpload").toBool();
  retryTimer_.setSingleShot(true);
  connect(&retryTimer_, &QTimer::timeout, this, &QrzLogbook::sendNext);
  QSqlQuery query(db_);
  query.exec("CREATE TABLE IF NOT EXISTS qrz_uploads (event_key TEXT PRIMARY KEY, state INTEGER NOT NULL, reason TEXT NOT NULL DEFAULT '')");
  query.exec("CREATE INDEX IF NOT EXISTS qrz_uploads_state_idx ON qrz_uploads(state)");
  refresh();
}

QrzLogbook::~QrzLogbook() {
  stopUpload();
  if (auto* reply = std::exchange(fetch_, nullptr)) reply->abort();
}

bool QrzLogbook::configure(bool autoUpload, const QString& key) {
  const auto entered = key.trimmed();
  if (entered.isEmpty() && !hasKey()) {
    setStatus("Enter your QRZ logbook API key.");
    return false;
  }
  bool saved = true;
  if (!entered.isEmpty() && entered != key_) {
    stopUpload();
    cancelDownload();
    key_ = entered;
    saved = SecretStore::write(apiKeyKey(), key_);
    // The key may belong to another logbook, so forget what the last one had.
    QSqlQuery query(db_);
    query.exec(QStringLiteral("DELETE FROM qrz_uploads WHERE state=%1").arg(sent));
    query.exec(QStringLiteral("UPDATE qrz_uploads SET state=%1, reason='' WHERE state=%2").arg(waitingToSend).arg(refusedByQrz));
  }
  autoUpload_ = autoUpload;
  QSettings settings;
  settings.setValue("qrz/logbookKeySaved", true);
  settings.setValue("qrz/logbookUpload", autoUpload_);
  paused_ = false;
  failures_ = 0;
  refresh();
  emit settingsChanged();
  if (!saved) setStatus("The key could not be saved to the system keychain; it is used for this session only.");
  else checkKey();
  return true;
}

void QrzLogbook::removeKey() {
  stopUpload();
  cancelDownload();
  key_.clear();
  autoUpload_ = false;
  static_cast<void>(SecretStore::remove(apiKeyKey()));
  QSettings settings;
  settings.remove("qrz/logbookKeySaved");
  settings.remove("qrz/logbookUpload");
  QSqlQuery query(db_);
  query.exec("DELETE FROM qrz_uploads");
  refresh();
  setStatus("QRZ Logbook key removed.");
  emit settingsChanged();
}

void QrzLogbook::stopUpload() {
  retryTimer_.stop();
  if (auto* reply = std::exchange(upload_, nullptr)) reply->abort();
}

QNetworkReply* QrzLogbook::post(const QList<QPair<QByteArray, QByteArray>>& form, int timeoutMs) {
  QByteArray body = "KEY=" + QUrl::toPercentEncoding(key_);
  for (const auto& [name, value] : form) body += '&' + name + '=' + value.toPercentEncoding();
  QNetworkRequest request(QUrl("https://logbook.qrz.com/api"));
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
  // QRZ requires an identifiable user agent.
  request.setHeader(QNetworkRequest::UserAgentHeader, "shDigital/" SHDIGI_VERSION);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  auto* reply = network_->post(request, body);
  QTimer::singleShot(timeoutMs, reply, [reply] { if (reply->isRunning()) reply->abort(); });
  return reply;
}

// name=value pairs joined by '&'. The guide does not say how ADIF is escaped
// inside a response, so accept it plain, HTML-escaped or URL-encoded.
QrzLogbook::Response QrzLogbook::parse(const QByteArray& body) {
  Response response;
  QByteArray rest = body.trimmed();
  const auto upper = rest.toUpper();
  auto at = upper.startsWith("ADIF=") ? 0 : upper.indexOf("&ADIF=");
  if (at >= 0) {
    const auto value = at + (upper[at] == '&' ? 6 : 5);
    qsizetype end = value;
    for (const QByteArray mark : {"<EOR>", "&LT;EOR&GT;", "%3CEOR%3E"})
      if (const auto last = upper.lastIndexOf(mark); last >= value) end = std::max(end, last + mark.size());
    auto adif = rest.sliced(value, end - value);
    if (!adif.contains('<')) {
      if (adif.contains("&lt;"))
        adif.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&#39;", "'").replace("&amp;", "&");
      else adif = QByteArray::fromPercentEncoding(adif.replace('+', ' '));
    }
    response.adif = adif;
    rest = rest.first(at) + rest.sliced(end);
  }
  for (const auto& pair : rest.split('&')) {
    const auto equals = pair.indexOf('=');
    if (equals <= 0) continue;
    auto value = pair.sliced(equals + 1);
    response.fields.insert(QString::fromLatin1(pair.first(equals)).trimmed().toUpper(),
                           QString::fromUtf8(QByteArray::fromPercentEncoding(value.replace('+', ' '))).simplified());
  }
  return response;
}

void QrzLogbook::checkKey() {
  setStatus("Checking the QRZ logbook key…");
  auto* reply = post({{"ACTION", "STATUS"}}, uploadTimeoutMs);
  upload_ = reply;
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    reply->deleteLater();
    if (reply != upload_) return;
    upload_ = nullptr;
    const auto response = parse(reply->readAll());
    if (response.result() == "OK") {
      setStatus(autoUpload_ ? "QRZ accepted the key. New QSOs upload automatically." : "QRZ accepted the key.");
      sendNext();
    } else if (response.valid()) {
      paused_ = true;
      setStatus(accountText(response));
    } else {
      setStatus("Could not reach the QRZ Logbook to check the key. Uploads will be tried later.");
      retryLater();
    }
  });
}

void QrzLogbook::qsoLogged(const QString& eventKey) {
  if (!autoUpload_) return;
  QSqlQuery query(db_);
  query.prepare("INSERT OR IGNORE INTO qrz_uploads(event_key,state) VALUES(?,?)");
  query.addBindValue(eventKey);
  query.addBindValue(waitingToSend);
  if (!query.exec()) setStatus("Could not queue the QSO for QRZ upload.");
  refresh();
}

void QrzLogbook::qsoEdited(const QString& eventKey) {
  // A correction is the usual answer to a refusal.
  QSqlQuery query(db_);
  query.prepare("UPDATE qrz_uploads SET state=?, reason='' WHERE event_key=? AND state=?");
  query.addBindValue(waitingToSend);
  query.addBindValue(eventKey);
  query.addBindValue(refusedByQrz);
  if (!query.exec() || query.numRowsAffected() == 0) return;
  refresh();
  sendNext();
}

void QrzLogbook::qsoDeleted(const QString& eventKey) {
  QSqlQuery query(db_);
  query.prepare("DELETE FROM qrz_uploads WHERE event_key=?");
  query.addBindValue(eventKey);
  query.exec();
  refresh();
}

void QrzLogbook::uploadAll() {
  if (!hasKey()) { setStatus("Enter your QRZ logbook API key."); return; }
  QSqlQuery query(db_);
  if (!query.exec(QStringLiteral("INSERT OR IGNORE INTO qrz_uploads(event_key,state) SELECT event_key,%1 FROM qsos ORDER BY started,id")
                      .arg(waitingToSend))) {
    setStatus("Could not queue the log for QRZ upload.");
    return;
  }
  if (query.numRowsAffected() <= 0 && !refused_ && !waiting_) {
    setStatus("Every QSO in the log has already been uploaded.");
    return;
  }
  retry();
}

void QrzLogbook::retry() {
  if (!hasKey()) return;
  QSqlQuery query(db_);
  query.exec(QStringLiteral("UPDATE qrz_uploads SET state=%1, reason='' WHERE state=%2").arg(waitingToSend).arg(refusedByQrz));
  paused_ = false;
  failures_ = 0;
  retryTimer_.stop();
  refresh();
  sendNext();
}

void QrzLogbook::sendNext() {
  if (!hasKey() || paused_ || upload_ || !waiting_) return;
  QString eventKey;
  QVariantMap entry;
  {
    QSqlQuery query(db_);
    query.setForwardOnly(true);
    query.prepare("SELECT u.event_key, q.data FROM qrz_uploads u JOIN qsos q ON q.event_key=u.event_key WHERE u.state=? ORDER BY u.rowid");
    query.addBindValue(waitingToSend);
    if (!query.exec()) { setStatus("Could not read the QSOs waiting for QRZ."); return; }
    while (query.next()) {
      if (held_ && held_(query.value(0).toString())) continue;
      eventKey = query.value(0).toString();
      entry = QJsonDocument::fromJson(query.value(1).toByteArray()).object().toVariantMap();
      break;
    }
  }
  if (eventKey.isEmpty()) return;
  retryTimer_.stop();
  const auto call = entry.value("call").toString();
  // No OPTION=REPLACE: it would overwrite contacts already confirmed on QRZ.
  auto* reply = post({{"ACTION", "INSERT"}, {"ADIF", StationStore::qsoAdifRecord(entry).trimmed()}}, uploadTimeoutMs);
  upload_ = reply;
  connect(reply, &QNetworkReply::finished, this, [this, eventKey, call, reply] { finishUpload(eventKey, call, reply); });
}

void QrzLogbook::finishUpload(const QString& eventKey, const QString& call, QNetworkReply* reply) {
  reply->deleteLater();
  if (reply != upload_) return;
  upload_ = nullptr;
  const auto response = parse(reply->readAll());
  const auto result = response.result();
  const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (!response.valid() && (http == 401 || http == 403)) {
    paused_ = true;
    setStatus(QStringLiteral("QRZ refused access (HTTP %1). %2 QSOs are waiting.").arg(http).arg(count(waiting_)));
    return;
  }
  if (!response.valid()) {
    retryLater();
    setStatus(QStringLiteral("QRZ Logbook is not reachable. %1 waiting; they will be sent later.")
                  .arg(waiting_ == 1 ? QStringLiteral("1 QSO is") : count(waiting_) + " QSOs are"));
    return;
  }
  failures_ = 0;
  // A lost reply makes us send a QSO twice; QRZ then calls it a duplicate.
  const bool duplicate = result == "FAIL" && response.reason().contains("duplicate", Qt::CaseInsensitive);
  if (result == "OK" || result == "REPLACE" || duplicate) {
    setState(eventKey, sent);
    auto text = duplicate ? call + " was already in the QRZ logbook." : "Uploaded " + call + " to the QRZ logbook.";
    if (waiting_) text += ' ' + count(waiting_) + " waiting.";
    setStatus(text);
  } else if (accountProblem(response)) {
    paused_ = true;
    setStatus(accountText(response));
    return;
  } else {
    setState(eventKey, refusedByQrz, response.reason().isEmpty() ? QStringLiteral("no reason given") : response.reason());
    setStatus("QRZ did not accept " + call + ".");
  }
  sendNext();
}

void QrzLogbook::retryLater() {
  // 1, 2, 4 … 32 minutes.
  retryTimer_.start(60'000 << std::min(failures_, 5));
  ++failures_;
}

void QrzLogbook::setState(const QString& eventKey, int state, const QString& reason) {
  QSqlQuery query(db_);
  query.prepare("UPDATE qrz_uploads SET state=?, reason=? WHERE event_key=?");
  query.addBindValue(state);
  query.addBindValue(reason.isNull() ? QStringLiteral("") : reason);  // a null string would bind NULL
  query.addBindValue(eventKey);
  if (!query.exec()) paused_ = true;  // do not send the same QSO over and over
  refresh();
}

void QrzLogbook::refresh() {
  waiting_ = refused_ = 0;
  refusedText_.clear();
  QSqlQuery query(db_);
  if (query.exec(QStringLiteral("SELECT state, COUNT(*) FROM qrz_uploads WHERE state<>%1 GROUP BY state").arg(sent)))
    while (query.next()) (query.value(0).toInt() == refusedByQrz ? refused_ : waiting_) = query.value(1).toInt();
  if (refused_ && query.exec(QStringLiteral("SELECT q.call, u.reason FROM qrz_uploads u JOIN qsos q ON q.event_key=u.event_key "
                                            "WHERE u.state=%1 ORDER BY u.rowid DESC LIMIT 5").arg(refusedByQrz))) {
    QStringList lines;
    while (query.next()) lines << query.value(0).toString() + ": " + query.value(1).toString();
    refusedText_ = lines.join('\n');
    if (refused_ > lines.size()) refusedText_ += "\nand " + count(refused_ - lines.size()) + " more";
  }
  emit changed();
}

void QrzLogbook::setStatus(const QString& status) {
  status_ = status;
  emit changed();
}

bool QrzLogbook::download(const QUrl& url) {
  if (downloading()) return false;
  if (!hasKey()) { setStatus("Enter your QRZ logbook API key."); return false; }
#ifdef Q_OS_IOS
  Q_UNUSED(url)
  const auto dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
  QDir().mkpath(dir);
  const auto path = dir + "/QRZ-log-" + QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmm") + ".adi";
#else
  const auto path = url.toLocalFile();
#endif
  auto file = std::make_unique<QSaveFile>(path);
  const QByteArray header = StationStore::adifFileHeader();
  if (!file->open(QIODevice::WriteOnly) || file->write(header) != header.size()) {
    setStatus("Cannot write the ADIF file: " + file->errorString());
    return false;
  }
  file_ = std::move(file);
  afterLogId_ = received_ = expected_ = 0;
  setStatus("Downloading the QRZ logbook…");
  fetchPage();
  return true;
}

void QrzLogbook::fetchPage() {
  auto* reply = post({{"ACTION", "FETCH"},
                      {"OPTION", "MAX:" + QByteArray::number(pageSize) + ",AFTERLOGID:" + QByteArray::number(afterLogId_)}},
                     fetchTimeoutMs);
  fetch_ = reply;
  connect(reply, &QNetworkReply::finished, this, [this, reply] { finishPage(reply); });
}

void QrzLogbook::finishPage(QNetworkReply* reply) {
  reply->deleteLater();
  if (reply != fetch_) return;
  fetch_ = nullptr;
  auto response = parse(reply->readAll());
  if (reply->error() != QNetworkReply::NoError && !response.valid()) {
    endDownload("QRZ download failed: the QRZ Logbook is not reachable. No file was saved.");
    return;
  }
  const bool none = response.fields.value("COUNT") == "0" && response.adif.isEmpty();
  if (response.result() != "OK" && !(response.result() == "FAIL" && none && response.reason().isEmpty())) {
    endDownload(!response.valid() ? QStringLiteral("QRZ download failed: unexpected answer. No file was saved.")
        : accountProblem(response) ? accountText(response)
        : "QRZ download failed: " + (response.reason().isEmpty() ? QStringLiteral("no reason given") : response.reason()) + ". No file was saved.");
    return;
  }
  // The page is saved as QRZ sent it, so no field is lost; only a header is dropped.
  if (const auto header = response.adif.toUpper().lastIndexOf("<EOH>"); header >= 0) response.adif.remove(0, header + 5);
  const auto records = StationStore::parseAdif(response.adif);
  qint64 last = -1;
  for (const auto& record : records) last = std::max(last, record.value("APP_QRZLOG_LOGID").toLongLong());
  // COUNT covers every match, not just this page.
  if (!received_) expected_ = response.fields.value("COUNT").toLongLong();
  if (!records.isEmpty()) {
    response.adif = response.adif.trimmed() + '\n';
    if (file_->write(response.adif) != response.adif.size()) {
      endDownload("Cannot write the ADIF file: " + file_->errorString());
      return;
    }
    received_ += records.size();
  }
  if (records.size() >= pageSize && !(expected_ > pageSize && received_ >= expected_)) {
    if (last < std::max<qint64>(afterLogId_, 1)) {
      endDownload("QRZ download failed: QRZ did not number its records. No file was saved.");
      return;
    }
    afterLogId_ = last + 1;
    setStatus(expected_ > received_ ? "Downloading the QRZ logbook… " + count(received_) + " of " + count(expected_)
                                    : "Downloading the QRZ logbook… " + count(received_));
    fetchPage();
    return;
  }
  if (received_ < expected_) {
    endDownload("QRZ download failed: only " + count(received_) + " of " + count(expected_) + " QSOs arrived. No file was saved.");
    return;
  }
  if (!received_) { endDownload("The QRZ logbook is empty. No file was saved."); return; }
  const auto path = file_->fileName();
  if (!file_->commit()) { endDownload("Cannot write the ADIF file: " + file_->errorString()); return; }
  file_.reset();
#ifdef Q_OS_IOS
  QString error;
  if (!shdigi::ios::shareFile(path, error)) { setStatus("Cannot share the QRZ log: " + error); return; }
#endif
  setStatus("Downloaded " + count(received_) + " QSOs from QRZ to " + QFileInfo(path).fileName() + ".");
}

void QrzLogbook::endDownload(const QString& status) {
  file_.reset();  // a QSaveFile that is not committed leaves nothing behind
  setStatus(status);
}

void QrzLogbook::cancelDownload() {
  if (!downloading()) return;
  if (auto* reply = std::exchange(fetch_, nullptr)) { reply->abort(); reply->deleteLater(); }
  endDownload("QRZ download cancelled.");
}
