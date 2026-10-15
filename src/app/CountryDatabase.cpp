// SPDX-License-Identifier: Apache-2.0
#include "CountryDatabase.hpp"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QXmlStreamReader>
#include <QFileInfo>
#include <QTimeZone>
#include <limits>
#include <zlib.h>
#include <algorithm>

namespace {
constexpr auto defaultKey = "a1a2215eea4990661a8ce55873a33c4ef290b49d";
qint64 date(const QString& text) {
  if (text.trimmed().isEmpty()) return 0;
  auto value = QDateTime::fromString(text, Qt::ISODate);
  if (!value.isValid()) value = QDateTime(QDate::fromString(text, Qt::ISODate), QTime(0, 0), QTimeZone::UTC);
  return value.isValid() ? value.toMSecsSinceEpoch() : std::numeric_limits<qint64>::min();
}
QString clean(QString call) { return call.remove('<').remove('>').trimmed().toUpper(); }
}
CountryDatabase::CountryDatabase(QObject* parent) : QObject(parent), network_(this) {
  QFile cached(cachePath());
  if (cached.open(QIODevice::ReadOnly) && loadXml(cached.readAll())) return;
  QFile bundled(":/countries/cty.csv");
  if (bundled.open(QIODevice::ReadOnly)) loadCsv(bundled.readAll());
}
QString CountryDatabase::cachePath() const {
  return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/cty.xml";
}
QString CountryDatabase::apiKey() const { return QSettings().value("country/apiKey", defaultKey).toString(); }
void CountryDatabase::setApiKey(const QString& key) { QSettings().setValue("country/apiKey", key.trimmed()); emit changed(); }
QByteArray CountryDatabase::unpack(const QByteArray& data, QString* error) {
  if (!data.startsWith(QByteArray::fromHex("1f8b"))) return data;
  z_stream stream{};
  stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
  stream.avail_in = static_cast<uInt>(data.size());
  if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) return {};
  QByteArray output;
  int result = Z_OK;
  while (result == Z_OK && output.size() < 64 * 1024 * 1024) {
    char chunk[32768];
    stream.next_out = reinterpret_cast<Bytef*>(chunk);
    stream.avail_out = sizeof(chunk);
    result = inflate(&stream, Z_NO_FLUSH);
    output.append(chunk, sizeof(chunk) - stream.avail_out);
  }
  inflateEnd(&stream);
  if (result != Z_STREAM_END) { if (error) *error = "Invalid or oversized gzip country file"; return {}; }
  return output;
}
bool CountryDatabase::loadXml(const QByteArray& xml, QString* error) {
  QHash<int, QVariantMap> entities;
  QHash<QString, QVector<Rule>> exact, prefixes;
  QXmlStreamReader reader(xml);
  QString section;
  bool root = false;
  int rules = 0;
  while (!reader.atEnd()) {
    reader.readNext();
    if (!reader.isStartElement()) continue;
    const auto tag = reader.name().toString();
    if (!root) {
      root = true;
      if (tag != "clublog") { reader.raiseError("Expected Club Log XML"); break; }
      continue;
    }
    if (tag == "entities" || tag == "prefixes" || tag == "exceptions" || tag == "invalid_operations") { section = tag; continue; }
    if ((section == "entities" && tag == "entity") ||
        (section == "prefixes" && tag == "prefix") ||
        (section == "exceptions" && tag == "exception") ||
        (section == "invalid_operations" && (tag == "invalid" || tag == "operation"))) {
      QHash<QString, QString> fields;
      while (reader.readNextStartElement()) {
        const auto name = reader.name().toString();
        fields.insert(name, reader.readElementText(QXmlStreamReader::SkipChildElements).trimmed());
      }
      if (section == "entities") {
        const auto id = fields.value("adif").toInt();
        if (id > 0 && !fields.value("name").isEmpty())
          entities[id] = {{"country", fields.value("name")}, {"dxcc", id},
                          {"continent", fields.value("cont")}, {"cqZone", fields.value("cqz").toInt()},
                          {"validFrom", date(fields.value("start"))}, {"validUntil", date(fields.value("end"))}};
      } else {
        Rule rule{clean(fields.value("call")), fields.value("adif").toInt(),
                  date(fields.value("start")), date(fields.value("end")), section == "invalid_operations"};
        if (rule.start == std::numeric_limits<qint64>::min() || rule.end == std::numeric_limits<qint64>::min()) { reader.raiseError("Invalid rule date"); break; }
        if (rule.call.isEmpty()) continue;
        (section == "prefixes" ? prefixes : exact)[rule.call].push_back(rule);
        ++rules;
      }
    }
  }
  if (reader.hasError() || entities.isEmpty() || rules == 0) {
    if (error) *error = reader.hasError() ? reader.errorString() : "Country XML contains no entities or rules";
    return false;
  }
  entities_ = std::move(entities); exact_ = std::move(exact); prefixes_ = std::move(prefixes);
  status_ = QString("Club Log: %1 entities, %2 rules").arg(entities_.size()).arg(rules);
  ++revision_; emit changed(); return true;
}
bool CountryDatabase::loadCsv(const QByteArray& csv) {
  QHash<int, QVariantMap> entities;
  QHash<QString, QVector<Rule>> exact, prefixes;
  for (const auto& line : csv.split('\n')) {
    const auto fields = QString::fromUtf8(line).split(',');
    if (fields.size() != 10) continue;
    const auto id = fields[2].toInt();
    entities[id] = {{"country", fields[1].trimmed()}, {"dxcc", id}, {"continent", fields[3].trimmed()}, {"cqZone", fields[4].toInt()}};
    for (auto prefix : fields[9].trimmed().remove(';').split(' ', Qt::SkipEmptyParts)) {
      const bool isExact = prefix.startsWith('=');
      if (isExact) prefix.remove(0, 1);
      prefix = prefix.split(QRegularExpression("[\\(\\[\\{<~]")).first();
      Rule rule{clean(prefix), id, 0, 0, false};
      if (!rule.call.isEmpty()) (isExact ? exact : prefixes)[rule.call].push_back(rule);
    }
  }
  if (entities.isEmpty() || prefixes.isEmpty()) return false;
  entities_ = std::move(entities); exact_ = std::move(exact); prefixes_ = std::move(prefixes);
  status_ = "Offline country data (update Club Log XML for current exceptions)";
  ++revision_; emit changed(); return true;
}
QVariantMap CountryDatabase::lookup(const QString& callsign, qint64 utc) const {
  if (!utc) utc = QDateTime::currentMSecsSinceEpoch();
  utc = (utc / 1000) * 1000;
  const auto call = clean(callsign);
  auto find = [&](const QHash<QString, QVector<Rule>>& index, const QString& key, bool* matched) -> QVariantMap {
    const auto it = index.constFind(key);
    if (it == index.cend()) return {};
    const Rule* best = nullptr;
    for (const auto& rule : *it) {
      if ((rule.start && utc < rule.start) || (rule.end && utc > rule.end)) continue;
      if (!best || rule.invalid || rule.start > best->start) best = &rule;
      if (rule.invalid) break;
    }
    if (!best) return {};
    *matched = true;
    if (best->invalid) return {};
    const auto entity = entities_.value(best->entity);
    const auto start = entity.value("validFrom").toLongLong();
    const auto end = entity.value("validUntil").toLongLong();
    return (start && utc < start) || (end && utc > end) ? QVariantMap{} : entity;
  };
  bool matched = false;
  auto entity = find(exact_, call, &matched);
  if (matched) return entity;
  if (prefixes_.contains(call)) {
    entity = find(prefixes_, call, &matched);
    if (matched) return entity;
  }
  const auto parts = call.split('/');
  if (parts.contains("MM") || parts.contains("AM")) return {};
  QStringList candidates;
  const QStringList suffixes{"P", "M", "QRP", "QRPP", "A", "B"};
  if (parts.size() > 1)
    for (const auto& part : parts)
      if (prefixes_.contains(part) && !suffixes.contains(part)) candidates << part;
  for (const auto& part : parts) if (!suffixes.contains(part) && part.size() > 1) candidates << part;
  for (const auto& candidate : candidates) {
    entity = find(exact_, candidate, &matched);
    if (matched) return entity;
    for (int length = candidate.size(); length > 0; --length) {
      entity = find(prefixes_, candidate.left(length), &matched);
      if (matched) return entity;
    }
  }
  return {};
}
bool CountryDatabase::install(const QByteArray& payload) {
  QString error;
  const auto xml = unpack(payload, &error);
  // Validate independently so a failed write preserves both the current data
  // and the last usable cache.
  CountryDatabase candidate;
  if (xml.isEmpty() || !candidate.loadXml(xml, &error)) { status_ = "Country update failed: " + error; emit changed(); return false; }
  QDir().mkpath(QFileInfo(cachePath()).absolutePath());
  QSaveFile file(cachePath());
  if (!file.open(QIODevice::WriteOnly) || file.write(xml) != xml.size() || !file.commit()) {
    status_ = "Country cache could not be saved"; emit changed(); return false;
  }
  return loadXml(xml);
}
bool CountryDatabase::importFile(const QUrl& url) {
  QFile file(url.toLocalFile());
  if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024 * 1024) { status_ = "Cannot read country XML file"; emit changed(); return false; }
  return install(file.readAll());
}
void CountryDatabase::update() {
  if (updating_) return;
  if (apiKey().trimmed().isEmpty()) { status_ = "Enter a Club Log API key"; emit changed(); return; }
  QUrl url("https://cdn.clublog.org/cty.php");
  QUrlQuery query; query.addQueryItem("api", apiKey()); url.setQuery(query);
  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader, "shDigi/0.1 country updater");
  request.setTransferTimeout(30000);
  updating_ = true; status_ = "Downloading Club Log country data…"; emit changed();
  auto* reply = network_.get(request);
  connect(reply, &QNetworkReply::downloadProgress, this, [reply](qint64 received, qint64 total) {
    if (received > 64 * 1024 * 1024 || total > 64 * 1024 * 1024) reply->abort();
  });
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    updating_ = false;
    if (reply->error() != QNetworkReply::NoError) {
      // Do not echo a URL that contains the API key.
      status_ = "Club Log download failed; keeping existing country data";
      emit changed();
    } else install(reply->readAll());
    reply->deleteLater();
  });
}

void CountryDatabase::updateIfNeeded() {
  const QFileInfo cached(cachePath());
  if (!cached.exists() || cached.lastModified().daysTo(QDateTime::currentDateTime()) >= 7) update();
}
