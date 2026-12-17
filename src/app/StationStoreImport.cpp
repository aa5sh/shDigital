// SPDX-License-Identifier: GPL-3.0-or-later
// ADIF import and logbook backups.
#include "StationStore.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUuid>

#include <cmath>

namespace {
constexpr qint64 maximumImportBytes = 256LL * 1024 * 1024;
// Loggers round times to the minute or note them a little differently, so the
// same contact from another log rarely has exactly our start time.
constexpr qint64 duplicateWindowMs = 10 * 60 * 1000;
constexpr int dailyBackupsKept = 10;
constexpr int importBackupsKept = 5;

using Record = QHash<QString, QString>;

QString decodeText(QByteArrayView bytes) {
  // ADI is meant to be ASCII; loggers write UTF-8 or a Latin code page.
  return bytes.isValidUtf8() ? QString::fromUtf8(bytes) : QString::fromLatin1(bytes);
}

QDateTime adifTime(const QString& date, const QString& time) {
  const auto day = QDate::fromString(date, QStringLiteral("yyyyMMdd"));
  const auto clock = QTime::fromString(time.size() == 4 ? time + QStringLiteral("00") : time, QStringLiteral("HHmmss"));
  return day.isValid() && clock.isValid() ? QDateTime(day, clock, QTimeZone::UTC) : QDateTime{};
}

// ADIF Location, "N041 42.894".
std::optional<double> coordinate(const QString& text) {
  static const QRegularExpression pattern(QStringLiteral("^([NSEW])([0-9]{3}) ([0-9]{2}(?:\\.[0-9]+)?)$"));
  const auto match = pattern.match(text.toUpper());
  if (!match.hasMatch()) return std::nullopt;
  const double value = match.captured(2).toDouble() + match.captured(3).toDouble() / 60.0;
  return match.captured(1) == QLatin1String("S") || match.captured(1) == QLatin1String("W") ? -value : value;
}

// A log entry from an ADIF record; nothing when it lacks what a QSO needs.
std::optional<QVariantMap> entryFromRecord(const Record& record) {
  QVariantMap entry;
  const auto call = record.value("CALL").toUpper();
  const auto started = adifTime(record.value("QSO_DATE"), record.value("TIME_ON"));
  if (!StationStore::validCallsign(call) || !started.isValid()) return std::nullopt;
  entry["call"] = call;
  entry["started"] = started.toMSecsSinceEpoch();

  auto ended = adifTime(record.value("QSO_DATE_OFF", record.value("QSO_DATE")), record.value("TIME_OFF"));
  // Without an end date, an earlier end time means the contact crossed midnight.
  if (ended.isValid() && ended < started && !record.contains("QSO_DATE_OFF")) ended = ended.addDays(1);
  entry["ended"] = (ended.isValid() && ended >= started ? ended : started).toMSecsSinceEpoch();

  // FT4 and FT2 are logged here as modes; ADIF has them as MFSK submodes.
  auto mode = record.value("MODE").toUpper();
  const auto submode = record.value("SUBMODE").toUpper();
  if (submode == QLatin1String("FT4") || submode == QLatin1String("FT2")) mode = submode;
  else if (!submode.isEmpty() && submode != mode) entry["submode"] = submode;
  if (mode.isEmpty()) return std::nullopt;
  entry["mode"] = mode;

  const double megahertz = record.value("FREQ").toDouble();
  if (std::isfinite(megahertz) && megahertz > 0 && megahertz < 1e6)
    entry["frequencyHz"] = static_cast<qulonglong>(std::llround(megahertz * 1e6));
  auto band = StationStore::bandForFrequency(entry.value("frequencyHz").toULongLong());
  if (band.isEmpty()) band = record.value("BAND").toLower();
  if (band.isEmpty()) return std::nullopt;
  entry["band"] = band;

  for (const auto& [key, tag] : {qMakePair("stationCall", "STATION_CALLSIGN"),
           qMakePair("reportSent", "RST_SENT"), qMakePair("reportReceived", "RST_RCVD"),
           qMakePair("country", "COUNTRY"), qMakePair("continent", "CONT"),
           qMakePair("name", "NAME"), qMakePair("email", "EMAIL"), qMakePair("web", "WEB"),
           qMakePair("qslVia", "QSL_VIA"), qMakePair("qth", "QTH"), qMakePair("address", "ADDRESS"),
           qMakePair("state", "STATE"), qMakePair("iota", "IOTA"),
           qMakePair("serialSent", "STX"), qMakePair("serialReceived", "SRX"),
           qMakePair("exchangeSent", "STX_STRING"), qMakePair("exchangeReceived", "SRX_STRING"),
           qMakePair("contestId", "CONTEST_ID"), qMakePair("contestClass", "CLASS"),
           qMakePair("arrlSection", "ARRL_SECT"), qMakePair("notes", "COMMENT")})
    if (const auto value = record.value(tag); !value.isEmpty()) entry[key] = value;
  if (!entry.contains("notes") && !record.value("NOTES").isEmpty()) entry["notes"] = record.value("NOTES");

  static const QRegularExpression grid(QStringLiteral("^[A-R]{2}[0-9]{2}(?:[A-X]{2}(?:[0-9]{2})?)?$"));
  for (const auto& [key, tag] : {qMakePair("grid", "GRIDSQUARE"), qMakePair("stationGrid", "MY_GRIDSQUARE")})
    if (const auto value = record.value(tag).toUpper(); grid.match(value).hasMatch()) entry[key] = value;
  for (const auto& [key, tag, maximum] : {std::tuple("dxcc", "DXCC", 999), std::tuple("cqz", "CQZ", 40), std::tuple("ituz", "ITUZ", 90)})
    if (const int value = record.value(tag).toInt(); value > 0 && value <= maximum) entry[key] = value;
  // "ST,County" for US entities.
  if (const auto county = record.value("CNTY").section(',', 1).trimmed(); !county.isEmpty()) entry["county"] = county;
  const auto lat = coordinate(record.value("LAT")), lon = coordinate(record.value("LON"));
  if (lat && lon) { entry["lat"] = *lat; entry["lon"] = *lon; }
  if (const double watts = record.value("TX_PWR").toDouble(); std::isfinite(watts) && watts > 0) entry["powerWatts"] = watts;
  return entry;
}
}  // namespace

// Records of an ADI file, tag names in upper case.
QList<QHash<QString, QString>> StationStore::parseAdif(const QByteArray& data) {
  QList<Record> records;
  Record record;
  qsizetype at = 0;
  while ((at = data.indexOf('<', at)) >= 0) {
    const auto close = data.indexOf('>', at);
    if (close < 0) break;
    const auto tag = data.mid(at + 1, close - at - 1).split(':');
    const auto name = tag.first().trimmed().toUpper();
    if (tag.size() == 1) {
      if (name == "EOH") record.clear();
      else if (name == "EOR") {
        if (!record.isEmpty()) records << record;
        record.clear();
      } else { ++at; continue; }  // a stray '<' in free text
      at = close + 1;
      continue;
    }
    bool ok = false;
    const auto length = tag[1].trimmed().toLongLong(&ok);
    if (!ok || length < 0 || name.isEmpty() || name.contains('<')) { ++at; continue; }
    if (length > data.size() - close - 1) break;  // the file was cut off
    if (length) record.insert(QString::fromLatin1(name), decodeText(QByteArrayView(data).sliced(close + 1, length)).trimmed());
    at = close + 1 + length;
  }
  return records;
}

bool StationStore::importAdif(const QUrl& url, const CountryLookup& lookup) {
  QFile file(url.toLocalFile());
  if (!file.open(QIODevice::ReadOnly)) return fail("Cannot read ADIF file: " + file.errorString());
  if (file.size() > maximumImportBytes) return fail("The ADIF file is too large to import");
  const auto records = parseAdif(file.readAll());
  if (records.isEmpty()) return fail("No QSOs found in " + QFileInfo(file).fileName() + "; choose an ADIF .adi file");
  if (!backup("logbook-before-import-" + QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd-HHmmss"),
              "logbook-before-import-*.sqlite", importBackupsKept))
    return fail("Nothing imported: " + status_);

  if (!db_.transaction()) return fail("Cannot import QSOs: " + db_.lastError().text());
  int added = 0, duplicates = 0, skipped = 0;
  QString error;
  {
    QSqlQuery same(db_), insert(db_);
    same.prepare("SELECT 1 FROM qsos WHERE call=? AND band=? AND mode=? AND started BETWEEN ? AND ? LIMIT 1");
    insert.prepare("INSERT INTO qsos(started,call,band,mode,data,event_key) VALUES(?,?,?,?,?,?)");
    for (const auto& record : records) {
      auto entry = entryFromRecord(record);
      if (!entry) { ++skipped; continue; }
      const auto started = entry->value("started").toLongLong();
      const auto call = entry->value("call"), band = entry->value("band"), mode = entry->value("mode");
      same.bindValue(0, call); same.bindValue(1, band); same.bindValue(2, mode);
      same.bindValue(3, started - duplicateWindowMs); same.bindValue(4, started + duplicateWindowMs);
      if (!same.exec()) { error = same.lastError().text(); break; }
      const bool duplicate = same.next();
      same.finish();
      if (duplicate) { ++duplicates; continue; }

      // The entity in the file was settled by that log (or by LoTW); the country
      // data fills it in, and adds the details when both agree.
      const auto entity = lookup ? lookup(call.toString(), started) : QVariantMap{};
      const int dxcc = entry->value("dxcc").toInt();
      if (!dxcc || dxcc == entity.value("dxcc").toInt())
        for (const auto* key : {"country", "dxcc", "continent", "cqZone"})
          if (entity.contains(key)) (*entry)[key] = entity.value(key);
      const auto key = QUuid::createUuid().toString(QUuid::WithoutBraces);
      (*entry)["eventKey"] = key;
      insert.bindValue(0, started); insert.bindValue(1, call); insert.bindValue(2, band); insert.bindValue(3, mode);
      insert.bindValue(4, QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(*entry)).toJson(QJsonDocument::Compact)));
      insert.bindValue(5, key);
      if (!insert.exec()) { error = insert.lastError().text(); break; }
      ++added;
    }
  }
  if (!error.isEmpty() || !db_.commit()) {
    if (error.isEmpty()) error = db_.lastError().text();
    db_.rollback();
    return fail("Nothing imported: " + error);
  }
  clearWorkedCaches();
  const QLocale locale;
  status_ = QStringLiteral("Imported %1 QSOs").arg(locale.toString(added));
  if (duplicates) status_ += QStringLiteral("; %1 already in the log").arg(locale.toString(duplicates));
  if (skipped) status_ += QStringLiteral("; %1 skipped (no usable callsign, date, band or mode)").arg(locale.toString(skipped));
  emit statusChanged();
  if (added) emit logChanged();
  return true;
}

bool StationStore::backupDaily() {
  return backup("logbook-" + QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd"),
                "logbook-2*.sqlite", dailyBackupsKept);
}

bool StationStore::backup(const QString& name, const QString& pattern, int keep) {
  const auto path = db_.databaseName();
  if (path == ":memory:") return true;
  {
    QSqlQuery query(db_);
    if (!query.exec("SELECT 1 FROM qsos LIMIT 1")) return fail("Cannot back up logbook: " + query.lastError().text());
    // Never let an empty log push out backups of a full one.
    if (!query.next()) return true;
  }
  QDir dir(QFileInfo(path).absolutePath() + "/backups");
  const auto target = dir.filePath(name + ".sqlite");
  if (QFile::exists(target)) return true;
  if (!dir.mkpath(".")) return fail("Cannot create the logbook backup folder");
  // Write under another name, so an interrupted copy never passes for a backup.
  const auto partial = target + ".partial";
  QFile::remove(partial);
  {
    QSqlQuery query(db_);
    query.prepare("VACUUM INTO ?");
    query.addBindValue(partial);
    if (!query.exec()) {
      const auto error = query.lastError().text();
      QFile::remove(partial);
      return fail("Cannot back up logbook: " + error);
    }
  }
  if (!QFile::rename(partial, target)) { QFile::remove(partial); return fail("Cannot save the logbook backup"); }
  // The names sort by date.
  const auto backups = dir.entryList({pattern}, QDir::Files, QDir::Name);
  for (qsizetype i = 0; i < backups.size() - keep; ++i) dir.remove(backups[i]);
  return true;
}
