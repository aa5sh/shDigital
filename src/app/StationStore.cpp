// SPDX-License-Identifier: GPL-3.0-or-later
#include "StationStore.hpp"
#include "SecretStore.hpp"
#ifdef Q_OS_IOS
#include "IosShare.hpp"
#endif
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTimeZone>
#include <QUuid>
#include <QRegularExpression>
#include <cmath>

StationStore::StationStore(QObject* parent, const QString& databasePath,
                           QNetworkAccessManager* qrzNetwork)
    : QObject(parent),
      qrzNetwork_(qrzNetwork ? qrzNetwork : new QNetworkAccessManager(this)),
      qrzUsername_(QSettings().value("qrz/username").toString()) {
  if (!qrzUsername_.isEmpty())
    if (const auto password = SecretStore::read(qrzPasswordKey())) qrzPassword_ = *password;
  if (profiles().isEmpty()) {
    const QSettings settings;
    saveProfile({{"name", "K4"}, {"radioType", "Elecraft K4"}, {"connectionMethod", "Network"},
                 {"host", settings.value("k4/host")}, {"port", settings.value("k4/port", 9205)},
                 {"password", settings.value("k4/password")}, {"mainMode", "FT8"}, {"subMode", "FT8"}});
  }
  // Move network passwords from the settings file into the system keychain.
  bool legacyPassword = QSettings().contains("k4/password");
  for (const auto& item : QSettings().value("radio/profiles").toList())
    legacyPassword = legacyPassword || item.toMap().contains("password");
  if (legacyPassword && writeProfiles(profiles())) QSettings().remove("k4/password");
  connectionName_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
  db_ = QSqlDatabase::addDatabase("QSQLITE", connectionName_);
  const auto path = databasePath.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/logbook.sqlite" : databasePath;
  if (path != ":memory:") QDir().mkpath(QFileInfo(path).absolutePath());
  db_.setDatabaseName(path);
  const bool opened = db_.open();
  qrzLogbook_ = std::make_unique<QrzLogbook>(db_, qrzNetwork_,
      [this](const QString& key) { return qrzPendingBroadcasts_.contains(key); });
  // A QSO is sent once its QRZ lookup is done, like the broadcast.
  connect(this, &StationStore::qsoReadyForBroadcast, qrzLogbook_.get(), [this] { qrzLogbook_->sendNext(); });
  if (!opened) { fail("Cannot open logbook: " + db_.lastError().text()); return; }
  QSqlQuery query(db_);
  if (!query.exec("CREATE TABLE IF NOT EXISTS qsos (id INTEGER PRIMARY KEY, event_key TEXT UNIQUE NOT NULL, started INTEGER NOT NULL, call TEXT NOT NULL, band TEXT NOT NULL, mode TEXT NOT NULL, data TEXT NOT NULL)")) {
    fail("Cannot initialize logbook: " + query.lastError().text()); return;
  }
  query.exec("CREATE INDEX IF NOT EXISTS worked_time_idx ON qsos(call, band, mode, started)");
  query.exec("DROP INDEX IF EXISTS worked_idx");  // covered by the one above
  query.exec("CREATE INDEX IF NOT EXISTS started_idx ON qsos(started)");
  status_ = "Local logbook ready";
}
StationStore::~StationStore() { qrzLogbook_.reset(); db_.close(); db_ = {}; QSqlDatabase::removeDatabase(connectionName_); }
bool StationStore::fail(const QString& text) { status_ = text; emit statusChanged(); return false; }
QVariantMap StationStore::migrateProfile(QVariantMap profile) {
  if (!profile.contains("adapterId")) {
    const auto type = profile.value("radioType", "Elecraft K4").toString();
    profile["adapterId"] = type == "Elecraft K4" ? "elecraft.k4" :
      type == "Icom IC-705" ? "icom.ic705" : type == "Yaesu FTX-1" ? "yaesu.ftx1" : "";
  }
  if (!profile.contains("pathId")) {
    const auto path = profile.value("connectionMethod", "Network").toString();
    profile["pathId"] = path == "Network" ? "network" :
      path == "Serial CAT + USB audio" ? "usb-audio-cat" : "unsupported";
  }
  profile["schemaVersion"] = 2;
  return profile;
}
QVariantList StationStore::profiles() const {
  auto list = QSettings().value("radio/profiles").toList();
  for (auto& item : list) {
    auto profile = migrateProfile(item.toMap());
    // Profiles written before keychain storage still carry the password inline.
    if (!profile.contains("password")) {
      if (const auto password = SecretStore::read(passwordKey(profile.value("id").toString())))
        profile["password"] = *password;
    }
    item = profile;
  }
  return list;
}
QString StationStore::passwordKey(const QString& profileId) {
  return QStringLiteral("radio-profile/") + profileId;
}
QVariantMap StationStore::activeProfile() const {
  const auto id = QSettings().value("radio/activeProfile").toString();
  const auto list = profiles();
  for (const auto& item : list) if (item.toMap().value("id").toString() == id) return item.toMap();
  return list.isEmpty() ? QVariantMap{} : list.first().toMap();
}
bool StationStore::writeProfiles(QVariantList list) {
  for (auto& item : list) {
    auto profile = item.toMap();
    if (!profile.contains("password")) continue;
    const auto key = passwordKey(profile.value("id").toString());
    const auto password = profile.take("password").toString();
    if (password.isEmpty()) static_cast<void>(SecretStore::remove(key));
    else if (SecretStore::read(key) != password && !SecretStore::write(key, password))
      return fail("Radio password could not be saved to the system keychain");
    item = profile;
  }
  QSettings settings; settings.setValue("radio/profiles", list); settings.sync();
  if (settings.status() != QSettings::NoError) return fail("Radio profiles could not be saved");
  QFile::setPermissions(settings.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
  emit profilesChanged();
  return true;
}
QString StationStore::saveProfile(QVariantMap profile) {
  const auto name = profile.value("name").toString().trimmed();
  profile = migrateProfile(profile);
  const int port = profile.value("pathId") == "network" ? profile.value("port", 9205).toInt() : 9205;
  if (name.isEmpty() || port < 1 || port > 65535) { fail("A profile needs a name and a valid port"); return {}; }
  auto list = profiles();
  auto id = profile.value("id").toString();
  if (id.isEmpty()) id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  profile["id"] = id; profile["name"] = name; profile["schemaVersion"] = 2;
  if (!profile.contains("radioType")) profile["radioType"] = "Elecraft K4";
  if (!profile.contains("connectionMethod")) profile["connectionMethod"] = "Network";
  bool replaced = false;
  for (auto& item : list) if (item.toMap().value("id").toString() == id) {
    const auto old = item.toMap();
    for (const auto* field : {"host", "port", "radioType", "connectionMethod", "audioInput", "audioOutput", "adapterId", "pathId", "serialPort", "baudRate", "mainChannel", "subChannel", "outputChannel", "outputLatencyMs"})
      if (old.value(field) != profile.value(field)) { profile["calibration"] = QVariantMap{}; break; }
    item = profile; replaced = true; break;
  }
  if (!replaced) {
    if (!profile.contains("calibration")) profile["calibration"] = QVariantMap{};
    list.append(profile);
  }
  if (QSettings().value("radio/activeProfile").toString().isEmpty()) QSettings().setValue("radio/activeProfile", id);
  if (!writeProfiles(list)) return {};
  status_ = "Radio profile saved"; emit statusChanged(); return id;
}
bool StationStore::activateProfile(const QString& id) {
  for (const auto& item : profiles()) if (item.toMap().value("id").toString() == id) {
    QSettings().setValue("radio/activeProfile", id); emit profilesChanged(); return true;
  }
  return fail("Radio profile not found");
}
bool StationStore::deleteProfile(const QString& id) {
  auto list = profiles();
  if (list.size() <= 1) return fail("Keep at least one radio profile");
  for (qsizetype i = 0; i < list.size(); ++i) if (list[i].toMap().value("id").toString() == id) {
    list.removeAt(i);
    static_cast<void>(SecretStore::remove(passwordKey(id)));
    if (activeProfile().value("id").toString() == id) QSettings().setValue("radio/activeProfile", list.first().toMap().value("id"));
    return writeProfiles(list);
  }
  return fail("Radio profile not found");
}
bool StationStore::autoLog() const { return QSettings().value("log/autoLog", true).toBool(); }
void StationStore::setAutoLog(bool value) { QSettings().setValue("log/autoLog", value); emit logChanged(); }
QVariantList StationStore::logEntries() const {
  QVariantList entries;
  QSqlQuery query(db_);
  if (query.exec("SELECT id,data FROM qsos ORDER BY started DESC,id DESC LIMIT 1000"))
    while (query.next()) {
      auto row = QJsonDocument::fromJson(query.value(1).toByteArray()).object().toVariantMap();
      row["id"] = query.value(0); entries << row;
    }
  return entries;
}
QString StationStore::bandForFrequency(quint64 hz) {
  struct Band { quint64 low, high; const char* name; };
  static constexpr Band bands[]{{1800000,2000000,"160m"},{3500000,4000000,"80m"},{5000000,5500000,"60m"},{7000000,7300000,"40m"},{10100000,10150000,"30m"},{14000000,14350000,"20m"},{18068000,18168000,"17m"},{21000000,21450000,"15m"},{24890000,24990000,"12m"},{28000000,29700000,"10m"},{50000000,54000000,"6m"},{70000000,71000000,"4m"},{144000000,148000000,"2m"},{420000000,450000000,"70cm"}};
  for (const auto& band : bands) if (hz >= band.low && hz <= band.high) return band.name;
  return {};
}
bool StationStore::validCallsign(const QString& call) {
  static const QRegularExpression shape("^[A-Z0-9]+(?:/[A-Z0-9]+)*$"), letter("[A-Z]"), digit("[0-9]");
  return shape.match(call).hasMatch() && call.contains(letter) && call.contains(digit);
}
void StationStore::clearWorkedCaches() { workedDxccCache_.clear(); workedGridCache_.clear(); }
// Keeps the caches current for a new QSO: rebuilding them reads every QSO on
// the band, which is slow with a large imported log.
void StationStore::noteWorked(const QVariantMap& entry) {
  const auto key = entry.value("band").toString() + '/' + entry.value("mode").toString();
  if (const auto it = workedDxccCache_.find(key); it != workedDxccCache_.end())
    if (const int dxcc = entry.value("dxcc").toInt(); dxcc > 0) it->insert(dxcc);
  if (const auto it = workedGridCache_.find(key); it != workedGridCache_.end())
    if (const auto grid = entry.value("grid").toString().left(4).toUpper(); grid.size() == 4) it->insert(grid);
}
bool StationStore::saveQso(QVariantMap entry) {
  entry["call"] = entry.value("call").toString().trimmed().toUpper();
  entry["mode"] = entry.value("mode").toString().trimmed().toUpper();
  const auto started = entry.value("started").toLongLong();
  const auto ended = entry.value("ended", started).toLongLong();
  const auto frequency = entry.value("frequencyHz").toULongLong();
  auto key = entry.value("eventKey").toString();
  if (key.isEmpty()) key = QUuid::createUuid().toString(QUuid::WithoutBraces);
  const auto id = entry.value("id").toLongLong();
  QSqlQuery existing(db_);
  existing.prepare(id > 0 ? "SELECT event_key,call,data FROM qsos WHERE id=?"
                         : "SELECT event_key,call,data FROM qsos WHERE event_key=?");
  existing.addBindValue(id > 0 ? QVariant(id) : QVariant(key));
  if (!existing.exec()) return fail("QSO lookup failed: " + existing.lastError().text());
  const bool found = existing.next();
  QVariantMap saved;
  if (found) {
    key = existing.value(0).toString();
    saved = QJsonDocument::fromJson(existing.value(2).toByteArray()).object().toVariantMap();
    if (existing.value(1) == entry.value("call")) {
      for (const auto& field : qrzFields()) {
        if (!entry.contains(field) && saved.contains(field)) entry[field] = saved.value(field);
      }
    }
  }
  existing.finish();
  // Imported QSOs may have other modes, only a band, or a date before 1970;
  // editing one keeps what it came with.
  const bool sameMode = found && saved.value("mode") == entry.value("mode");
  const bool sameFrequency = found && saved.value("frequencyHz").toULongLong() == frequency;
  if (!validCallsign(entry.value("call").toString()) || ended < started ||
      (started <= 0 && !(found && saved.value("started").toLongLong() == started)) ||
      (!frequency && !sameFrequency) ||
      (!sameMode && !QStringList{"FT8", "FT4", "FT2", "CW", "RTTY"}.contains(entry.value("mode").toString())))
    return fail("Check callsign, UTC start/end, frequency, and mode (FT8, FT4, FT2, CW, RTTY) before saving");
  if (!sameMode) entry.remove("submode");
  entry["ended"] = ended;
  entry["band"] = sameFrequency ? saved.value("band").toString() : bandForFrequency(frequency);
  entry["eventKey"] = key;
  QSqlQuery query(db_);
  if (id > 0) {
    query.prepare("UPDATE qsos SET started=?,call=?,band=?,mode=?,data=? WHERE id=?");
  } else {
    query.prepare("INSERT INTO qsos(started,call,band,mode,data,event_key) VALUES(?,?,?,?,?,?) ON CONFLICT(event_key) DO UPDATE SET started=excluded.started,call=excluded.call,band=excluded.band,mode=excluded.mode,data=excluded.data");
  }
  query.addBindValue(started); query.addBindValue(entry.value("call")); query.addBindValue(entry.value("band")); query.addBindValue(entry.value("mode"));
  query.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(entry)).toJson(QJsonDocument::Compact)));
  query.addBindValue(id > 0 ? QVariant(id) : QVariant(key));
  if (!query.exec() || (id > 0 && query.numRowsAffected() == 0)) return fail("QSO save failed: " + query.lastError().text());
  if (found) clearWorkedCaches(); else noteWorked(entry);
  status_ = "QSO saved: " + entry.value("call").toString(); emit statusChanged(); emit logChanged();
  if (found) qrzLogbook_->qsoEdited(key);
  else if (id <= 0) {
    qrzLogbook_->qsoLogged(key);
    queueQrz(entry);
  }
  return true;
}
bool StationStore::deleteQso(qint64 id) {
  QSqlQuery query(db_);
  query.prepare("SELECT event_key FROM qsos WHERE id=?"); query.addBindValue(id);
  const auto key = query.exec() && query.next() ? query.value(0).toString() : QString{};
  query.prepare("DELETE FROM qsos WHERE id=?"); query.addBindValue(id);
  if (!query.exec()) return fail("Cannot delete QSO: " + query.lastError().text());
  qrzLogbook_->qsoDeleted(key);
  clearWorkedCaches();
  emit logChanged(); return true;
}
bool StationStore::worked(const QString& call, const QString& band, const QString& mode) const {
  QSqlQuery query(db_); query.prepare("SELECT 1 FROM qsos WHERE call=? AND band=? AND mode=? LIMIT 1");
  query.addBindValue(call.trimmed().toUpper()); query.addBindValue(band); query.addBindValue(mode.toUpper());
  return query.exec() && query.next();
}
bool StationStore::workedDxcc(int dxcc, const QString& band, const QString& mode) const {
  if (dxcc <= 0 || band.isEmpty()) return false;
  const auto normalizedMode = mode.trimmed().toUpper();
  const auto key = band + '/' + normalizedMode;
  if (!workedDxccCache_.contains(key)) {
    QSqlQuery query(db_);
    query.prepare("SELECT data FROM qsos WHERE band=? AND mode=?");
    query.addBindValue(band);
    query.addBindValue(normalizedMode);
    if (!query.exec()) return false;
    QSet<int> entities;
    while (query.next()) {
      const auto entry = QJsonDocument::fromJson(query.value(0).toByteArray()).object();
      const auto entity = entry.value("dxcc").toInt();
      if (entity > 0) entities.insert(entity);
    }
    workedDxccCache_.insert(key, entities);
  }
  return workedDxccCache_.value(key).contains(dxcc);
}
bool StationStore::workedGrid(const QString& grid, const QString& band, const QString& mode) const {
  const auto square = grid.left(4).toUpper();
  if (square.size() < 4 || band.isEmpty()) return false;
  const auto key = band + '/' + mode.trimmed().toUpper();
  if (!workedGridCache_.contains(key)) {
    QSqlQuery query(db_);
    query.prepare("SELECT data FROM qsos WHERE band=? AND mode=?");
    query.addBindValue(band);
    query.addBindValue(mode.trimmed().toUpper());
    if (!query.exec()) return false;
    QSet<QString> squares;
    while (query.next()) {
      const auto logged = QJsonDocument::fromJson(query.value(0).toByteArray()).object()
                              .value("grid").toString().left(4).toUpper();
      if (logged.size() == 4) squares.insert(logged);
    }
    workedGridCache_.insert(key, squares);
  }
  return workedGridCache_.value(key).contains(square);
}
bool StationStore::workedOnUtcDate(const QString& call, const QString& band,
                                   const QString& mode, const QDate& date) const {
  if (!date.isValid() || band.isEmpty()) return false;
  const auto start = date.startOfDay(QTimeZone::UTC).toMSecsSinceEpoch();
  const auto end = date.addDays(1).startOfDay(QTimeZone::UTC).toMSecsSinceEpoch();
  // Query the entire logbook, including entries outside the displayed 1,000.
  QSqlQuery query(db_);
  query.prepare("SELECT 1 FROM qsos WHERE call=? AND band=? AND mode=? AND started>=? AND started<? LIMIT 1");
  query.addBindValue(call.trimmed().toUpper());
  query.addBindValue(band);
  query.addBindValue(mode.trimmed().toUpper());
  query.addBindValue(start);
  query.addBindValue(end);
  return query.exec() && query.next();
}
namespace {
constexpr char adifHeader[] = "\n<ADIF_VER:5>3.1.4 <PROGRAMID:9>shDigital <EOH>\n";

// ADIF Location: "XDDD MM.MMM", hemisphere then degrees and decimal minutes.
QString adifCoordinate(double value, bool latitude) {
  const QChar hemisphere = latitude ? (value < 0 ? 'S' : 'N') : (value < 0 ? 'W' : 'E');
  value = std::abs(value);
  int degrees = static_cast<int>(std::floor(value));
  double minutes = std::round((value - degrees) * 60.0 * 1000.0) / 1000.0;
  if (minutes >= 60.0) { ++degrees; minutes = 0.0; }
  return QStringLiteral("%1%2 %3").arg(hemisphere).arg(degrees, 3, 10, QChar('0'))
      .arg(minutes, 6, 'f', 3, QChar('0'));
}

QByteArray adifRecord(const QVariantMap& row) {
  QByteArray output;
  auto field = [](const char* name, const QString& value) -> QByteArray {
    if (value.isEmpty()) return {};
    // ADI uses ASCII. Keep the original text in the local QSO.
    QByteArray data;
    for (const auto character : value.normalized(QString::NormalizationForm_KD)) {
      if (character.isMark()) continue;
      const auto code = character.unicode();
      if ((code >= 32 && code <= 126) || code == '\r' || code == '\n')
        data += static_cast<char>(code);
      else
        data += character.isSpace() ? ' ' : '?';
    }
    if (data.isEmpty()) return {};
    return QByteArray("<") + name + ":" + QByteArray::number(data.size()) + ">" + data + " ";
  };
  const auto start = QDateTime::fromMSecsSinceEpoch(row.value("started").toLongLong(), QTimeZone::UTC);
  const auto end = QDateTime::fromMSecsSinceEpoch(row.value("ended").toLongLong(), QTimeZone::UTC);
  output += field("CALL", row.value("call").toString()) +
            field("QSO_DATE", start.toString("yyyyMMdd")) + field("TIME_ON", start.toString("HHmmss")) +
            field("QSO_DATE_OFF", end.toString("yyyyMMdd")) + field("TIME_OFF", end.toString("HHmmss"));
  // FT4 and FT2 are MFSK submodes in ADIF (FT2 since ADIF 3.1.7).
  const auto mode = row.value("mode").toString();
  const bool mfsk = mode == "FT4" || mode == "FT2";
  output += field("MODE", mfsk ? "MFSK" : mode);
  output += field("SUBMODE", mfsk ? mode : row.value("submode").toString());
  if (row.value("frequencyHz").toDouble() > 0)
    output += field("FREQ", QString::number(row.value("frequencyHz").toDouble() / 1e6, 'f', 6));
  for (const auto& [tag, key] : {qMakePair("BAND", "band"), qMakePair("GRIDSQUARE", "grid"),
                                qMakePair("STATION_CALLSIGN", "stationCall"), qMakePair("MY_GRIDSQUARE", "stationGrid"),
                                qMakePair("RST_SENT", "reportSent"), qMakePair("RST_RCVD", "reportReceived"),
                                qMakePair("COUNTRY", "country"), qMakePair("CONT", "continent"),
                                qMakePair("NAME", "name"), qMakePair("EMAIL", "email"),
                                qMakePair("WEB", "web"), qMakePair("QSL_VIA", "qslVia"),
                                qMakePair("QTH", "qth"), qMakePair("ADDRESS", "address"),
                                qMakePair("STATE", "state"), qMakePair("IOTA", "iota"),
                                qMakePair("STX", "serialSent"), qMakePair("SRX", "serialReceived"),
                                qMakePair("SRX_STRING", "exchangeReceived"),
                                qMakePair("STX_STRING", "exchangeSent"), qMakePair("CONTEST_ID", "contestId"),
                                qMakePair("CLASS", "contestClass"), qMakePair("ARRL_SECT", "arrlSection")}) {
    output += field(tag, row.value(key).toString());
  }
  // ADIF defines CNTY as "ST,County" for US entities (USA, Alaska, Hawaii).
  const int dxcc = row.value("dxcc").toInt();
  if ((dxcc == 291 || dxcc == 6 || dxcc == 110) && !row.value("state").toString().isEmpty())
    if (const auto county = row.value("county").toString(); !county.isEmpty())
      output += field("CNTY", row.value("state").toString() + ',' + county);
  if (row.contains("lat") && row.contains("lon")) {
    output += field("LAT", adifCoordinate(row.value("lat").toDouble(), true));
    output += field("LON", adifCoordinate(row.value("lon").toDouble(), false));
  }
  // The QRZ zone is station-specific; the country file gives the entity default.
  const int cqz = row.value("cqz").toInt() > 0 ? row.value("cqz").toInt() : row.value("cqZone").toInt();
  if (cqz > 0) output += field("CQZ", QString::number(cqz));
  if (row.value("ituz").toInt() > 0) output += field("ITUZ", row.value("ituz").toString());
  output += field("COMMENT", row.value("notes", row.value("comments")).toString());
  if (dxcc > 0) output += field("DXCC", QString::number(dxcc));
  if (row.value("powerWatts").toDouble() > 0)
    output += field("TX_PWR", QString::number(row.value("powerWatts").toDouble(), 'f', 1));
  return output + "<EOR>\n";
}
}

QByteArray StationStore::qsoAdif(const QVariantMap& entry) {
  return adifHeader + adifRecord(entry);
}

QByteArray StationStore::qsoAdifRecord(const QVariantMap& entry) { return adifRecord(entry); }
QByteArray StationStore::adifFileHeader() { return adifHeader; }

std::optional<QByteArray> StationStore::adifExportData() {
  QByteArray output(adifHeader);
  QSqlQuery query(db_);
  if (!query.exec("SELECT data FROM qsos ORDER BY started,id")) { fail("Cannot read logbook for export"); return std::nullopt; }
  while (query.next()) {
    const auto row = QJsonDocument::fromJson(query.value(0).toByteArray()).object().toVariantMap();
    output += adifRecord(row);
  }
  return output;
}

bool StationStore::shareAdif() {
#ifdef Q_OS_IOS
  const auto output = adifExportData();
  if (!output) return false;
  const auto dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
  const auto path = dir + QStringLiteral("/shDigital-log-%1.adi")
      .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmm")));
  QFile file(path);
  if (!QDir().mkpath(dir) || !file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
      file.write(*output) != output->size()) return fail("Cannot write ADIF file");
  file.close();
  QString error;
  if (!shdigi::ios::shareFile(path, error)) return fail(QStringLiteral("Cannot share ADIF file: ") + error);
  status_ = "ADIF ready to share"; emit statusChanged(); return true;
#else
  return fail("Sharing the log is only available on iPad");
#endif
}

bool StationStore::exportAdif(const QUrl& url) {
  const auto data = adifExportData();
  if (!data) return false;
  const QByteArray& output = *data;
  QSaveFile file(url.toLocalFile());
  if (!file.open(QIODevice::WriteOnly) || file.write(output) != output.size() || !file.commit()) return fail("Cannot write ADIF file");
  status_ = "ADIF exported"; emit statusChanged(); return true;
}
