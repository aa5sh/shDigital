// SPDX-License-Identifier: GPL-3.0-or-later
#include "CountryDatabase.hpp"
#include "StationStore.hpp"
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QNetworkReply>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTimeZone>
#include <zlib.h>

namespace {
const QByteArray xml = R"(<clublog>
<entities><entity><adif>291</adif><name>UNITED STATES OF AMERICA</name><cont>NA</cont><cqz>5</cqz></entity>
<entity><adif>29</adif><name>CANARY ISLANDS</name><cont>AF</cont></entity>
<entity><adif>6</adif><name>ALASKA</name><cont>NA</cont></entity></entities>
<exceptions><exception record="1"><call>K1SPECIAL</call><entity>ALASKA</entity><adif>6</adif><start>2026-01-01T00:00:00+00:00</start><end>2026-02-01T23:59:59+00:00</end></exception></exceptions>
<prefixes><prefix><call>K</call><entity>USA</entity><adif>291</adif></prefix>
<prefix><call>W</call><adif>291</adif></prefix><prefix><call>EA8</call><adif>29</adif></prefix></prefixes>
<invalid_operations><invalid><call>K1BAD</call><start>2026-01-01T00:00:00+00:00</start><end>2026-12-31T23:59:59+00:00</end></invalid></invalid_operations></clublog>)";
qint64 utc(const QString& iso) { return QDateTime::fromString(iso, Qt::ISODate).toMSecsSinceEpoch(); }
QByteArray gzip(const QByteArray& source) {
  z_stream stream{};
  if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) return {};
  QByteArray result(source.size() * 2 + 200, '\0');
  stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(source.constData())); stream.avail_in = source.size();
  stream.next_out = reinterpret_cast<Bytef*>(result.data()); stream.avail_out = result.size();
  const auto status = deflate(&stream, Z_FINISH); const auto size = stream.total_out;
  deflateEnd(&stream);
  if (status != Z_STREAM_END) return {};
  result.resize(size); return result;
}

class QrzReply final : public QNetworkReply {
 public:
  QrzReply(const QNetworkRequest& request, QByteArray body, QObject* parent)
      : QNetworkReply(parent) {
    buffer_.setData(body);
    buffer_.open(QIODevice::ReadOnly);
    setRequest(request);
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, 200);
    open(QIODevice::ReadOnly | QIODevice::Unbuffered);
    QTimer::singleShot(0, this, [this] {
      if (isFinished()) return;
      setFinished(true);
      emit finished();
    });
  }
  void abort() override {
    if (isFinished()) return;
    setError(OperationCanceledError, "Cancelled");
    setFinished(true);
    emit finished();
  }
 protected:
  qint64 readData(char* data, qint64 size) override { return buffer_.read(data, size); }
 private:
  QBuffer buffer_;
};

class QrzNetwork final : public QNetworkAccessManager {
 public:
  QList<QByteArray> requests;
  QQueue<QByteArray> responses;
 protected:
  QNetworkReply* createRequest(Operation, const QNetworkRequest& request, QIODevice* data) override {
    requests << data->readAll();
    return new QrzReply(request, responses.isEmpty() ? QByteArray{} : responses.dequeue(), this);
  }
};
}
class StationServicesTests : public QObject {
  Q_OBJECT
  QTemporaryDir settings_;
 private slots:
  void initTestCase() {
    QCoreApplication::setOrganizationName("shDigitalTests");
    QCoreApplication::setApplicationName("StationServicesTests");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
  }
  void init() { QSettings().clear(); }
  void radioPathMigration() {
    StationStore store;
    const QVariantMap legacy{{"id", "legacy"}, {"name", "Old Icom"},
      {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"},
      {"password", "secret"}, {"layout", QVariantMap{{"mainTxAudioHz", 1750}}},
      {"calibration", QVariantMap{{"valid", true}}}};
    QSettings().setValue("radio/profiles", QVariantList{legacy});
    auto migrated = store.profiles().first().toMap();
    QCOMPARE(migrated.value("adapterId").toString(), QString("icom.ic705"));
    QCOMPARE(migrated.value("pathId").toString(), QString("network"));
    QCOMPARE(migrated.value("password"), legacy.value("password"));
    QCOMPARE(migrated.value("calibration"), legacy.value("calibration"));
    QVERIFY(!store.saveProfile(migrated).isEmpty());
    // Saving moves the password out of the settings file into the secret store.
    QVERIFY(!QSettings().value("radio/profiles").toList().first().toMap().contains("password"));
    QCOMPARE(store.profiles().first().toMap().value("password"), legacy.value("password"));
    QCOMPARE(store.profiles().first().toMap().value("layout"), legacy.value("layout"));
    const auto id = store.saveProfile({{"name", "USB"}, {"radioType", "Yaesu FTX-1"},
      {"connectionMethod", "Serial CAT + USB audio"}, {"serialPort", "fake"},
      {"audioInput", "saved-device"}, {"port", 0}});
    QVERIFY(!id.isEmpty()); QVERIFY(store.activateProfile(id));
    auto usb=store.activeProfile();
    QCOMPARE(usb.value("adapterId").toString(),QString("yaesu.ftx1"));
    QCOMPARE(usb.value("pathId").toString(),QString("usb-audio-cat"));
    usb["calibration"]=QVariantMap{{"valid",true}}; QVERIFY(!store.saveProfile(usb).isEmpty());
    usb["audioInput"]="different-device"; QVERIFY(!store.saveProfile(usb).isEmpty());
    QVERIFY(store.activeProfile().value("calibration").toMap().isEmpty());
  }
  void countryRules() {
    CountryDatabase countries;
    QVERIFY(countries.loadXml(xml));
    QCOMPARE(countries.lookup("<k1abc>").value("dxcc").toInt(), 291);
    QCOMPARE(countries.lookup("EA8/K1ABC").value("dxcc").toInt(), 29);
    QCOMPARE(countries.lookup("W1AW/EA8").value("dxcc").toInt(), 29);
    QCOMPARE(countries.lookup("K1ABC/P").value("dxcc").toInt(), 291);
    QVERIFY(countries.lookup("K1ABC/MM").isEmpty());
    QCOMPARE(countries.lookup("K1SPECIAL", utc("2026-01-15T12:00:00Z")).value("dxcc").toInt(), 6);
    QCOMPARE(countries.lookup("K1SPECIAL", utc("2026-02-01T23:59:59.999Z")).value("dxcc").toInt(), 6);
    QCOMPARE(countries.lookup("K1SPECIAL", utc("2026-03-01T12:00:00Z")).value("dxcc").toInt(), 291);
    QVERIFY(countries.lookup("K1BAD", utc("2026-06-01T00:00:00Z")).isEmpty());
    QCOMPARE(countries.lookup("K1BAD", utc("2027-06-01T00:00:00Z")).value("dxcc").toInt(), 291);
    QVERIFY(!countries.loadXml("<html>no country data</html>"));
    QCOMPARE(countries.lookup("K1ABC").value("dxcc").toInt(), 291);
    QCOMPARE(CountryDatabase::unpack(gzip(xml)), xml);
    QString error;
    QVERIFY(CountryDatabase::unpack(gzip(xml).chopped(5), &error).isEmpty());
    QVERIFY(!error.isEmpty());
    QVERIFY(countries.loadCsv("K,United States,291,NA,5,8,0,0,0,K W =KL1XYZ;\n"));
    QCOMPARE(countries.lookup("W1AW").value("dxcc").toInt(), 291);
  }
  void actualClubLogData() {
    const auto path = qEnvironmentVariable("SHDIGI_CTY_TEST_XML");
    if (path.isEmpty()) QSKIP("Set SHDIGI_CTY_TEST_XML for a downloaded Club Log XML integration check");
    QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly));
    CountryDatabase countries;
    QString error;
    QVERIFY2(countries.loadXml(file.readAll(), &error), qPrintable(error));
    QCOMPARE(countries.lookup("AA5SH").value("dxcc").toInt(), 291);
    QCOMPARE(countries.lookup("VE3ABC").value("dxcc").toInt(), 1);
    QCOMPARE(countries.lookup("EA8/AA5SH").value("dxcc").toInt(), 29);
    QCOMPARE(countries.lookup("KL7ABC").value("dxcc").toInt(), 6);
    QCOMPARE(countries.lookup("JA1ABC").value("dxcc").toInt(), 339);
    QVERIFY(countries.status().contains("402 entities"));
  }
  void clubLogDownload() {
    if (!qEnvironmentVariableIsSet("SHDIGI_CTY_TEST_DOWNLOAD")) QSKIP("Live download test is opt-in");
    CountryDatabase countries;
    countries.update();
    QTRY_VERIFY_WITH_TIMEOUT(!countries.updating(), 40000);
    QVERIFY2(countries.status().startsWith("Club Log:"), qPrintable(countries.status()));
    QCOMPARE(countries.lookup("AA5SH").value("dxcc").toInt(), 291);
    CountryDatabase cached;
    QCOMPARE(cached.lookup("AA5SH").value("dxcc").toInt(), 291);
    QVERIFY(cached.status().startsWith("Club Log:"));
  }
  void profilesAndPersistence() {
    QTemporaryDir dir;
    QString second;
    {
      StationStore store(nullptr, dir.filePath("log.sqlite"));
      const auto first = store.activeProfile().value("id").toString();
      second = store.saveProfile({{"name", "Remote K4"}, {"radioType", "Elecraft K4"}, {"host", "192.0.2.20"}, {"port", 9205}, {"password", "saved-test-password"}, {"layout", QVariantMap{{"width", 1280}, {"subEnabled", false}}}});
      QVERIFY2(!second.isEmpty(), qPrintable(store.status())); QVERIFY(second != first);
      QVERIFY(store.activateProfile(second));
      QCOMPARE(store.activeProfile().value("password").toString(), QString("saved-test-password"));
      QCOMPARE(store.activeProfile().value("layout").toMap().value("width").toInt(), 1280);
      QVERIFY(store.deleteProfile(first));
      QVERIFY(!store.deleteProfile(second));
    }
    StationStore reopened(nullptr, dir.filePath("log.sqlite"));
    QCOMPARE(reopened.activeProfile().value("id").toString(), second);
    QCOMPARE(reopened.activeProfile().value("password").toString(), QString("saved-test-password"));
  }
  void workedDxcc() {
    StationStore store(nullptr, ":memory:");
    QVariantMap entry{{"call", "K1ABC"}, {"mode", "FT8"}, {"dxcc", 291},
                      {"frequencyHz", 14'074'000}, {"started", utc("2026-10-16T12:00:00Z")}};
    QVERIFY(store.saveQso(entry));
    QVERIFY(store.workedDxcc(291, "20m", "FT8"));
    QVERIFY(!store.workedDxcc(291, "40m", "FT8"));
    QVERIFY(!store.workedDxcc(291, "20m", "FT4"));
    QVERIFY(!store.workedDxcc(339, "20m", "FT8"));
    QVERIFY(!store.workedDxcc(0, "20m", "FT8"));
    QVERIFY(store.deleteQso(store.logEntries().first().toMap().value("id").toLongLong()));
    QVERIFY(!store.workedDxcc(291, "20m", "FT8"));
  }
  void workedOnUtcDate() {
    QTemporaryDir dir;
    const auto path = dir.filePath("worked.sqlite");
    const QDate date(2026, 10, 16);
    {
      StationStore store(nullptr, path);
      auto save = [&](const QString& call, const QString& time) {
        return store.saveQso({{"call", call}, {"mode", "FT8"},
            {"frequencyHz", 14'075'500}, {"started", utc(time)}});
      };
      QVERIFY(save("K1ABC", "2026-10-16T00:00:00Z"));
      QVERIFY(save("W1XYZ", "2026-10-16T23:59:59.999Z"));
      QVERIFY(save("N1ABC", "2026-10-15T23:59:59.999Z"));
      QVERIFY(save("N2ABC", "2026-10-17T00:00:00Z"));
      QVERIFY(store.workedOnUtcDate(" k1abc ", "20m", " ft8 ", date));
      QVERIFY(store.workedOnUtcDate("W1XYZ", "20m", "FT8", date));
      QVERIFY(!store.workedOnUtcDate("N1ABC", "20m", "FT8", date));
      QVERIFY(!store.workedOnUtcDate("N2ABC", "20m", "FT8", date));
      QVERIFY(!store.workedOnUtcDate("K1ABC", "40m", "FT8", date));
      QVERIFY(!store.workedOnUtcDate("K1ABC", "20m", "FT4", date));
      QVERIFY(!store.workedOnUtcDate("K1ABC", "20m", "FT8", date.addDays(1)));
      // The worked check must not depend on the capped UI history.
      for (int i = 0; i < 1001; ++i)
        QVERIFY(save(QString("K%1XYZ").arg(i), "2026-10-16T12:00:00Z"));
      QCOMPARE(store.logEntries().size(), 1000);
      QVERIFY(store.workedOnUtcDate("K1ABC", "20m", "FT8", date));
    }
    StationStore reopened(nullptr, path);
    QVERIFY(reopened.workedOnUtcDate("K1ABC", "20m", "FT8", date));
    auto entries = reopened.logEntries();
    const auto entry = entries.first().toMap();
    const auto call = entry.value("call").toString();
    QVERIFY(reopened.deleteQso(entry.value("id").toLongLong()));
    QVERIFY(!reopened.workedOnUtcDate(call, "20m", "FT8", date));
  }
  void logbookAndAdif() {
    QTemporaryDir dir;
    const auto db = dir.filePath("log.sqlite");
    QVariantMap entry{{"eventKey", "unique-qso"}, {"call", "k1abc"}, {"mode", "FT4"}, {"started", utc("2026-10-15T23:59:50Z")}, {"ended", utc("2026-10-16T00:00:20Z")}, {"frequencyHz", 14081500}, {"grid", "FN20"}, {"stationCall", "AA5SH"}, {"stationGrid", "EM13"}, {"reportSent", "-10"}, {"reportReceived", "-08"}, {"country", "United States"}, {"dxcc", 291}, {"powerWatts", 25.0}};
    {
      StationStore store(nullptr, db);
      QVERIFY(store.saveQso(entry)); QVERIFY(store.saveQso(entry));
      QCOMPARE(store.logEntries().size(), 1);
      QVERIFY(store.worked("K1ABC", "20m", "FT4")); QVERIFY(!store.worked("K1ABC", "20m", "FT8"));
      auto saved = store.logEntries().first().toMap(); saved["notes"] = "edited";
      saved["name"] = QString::fromUtf8("José Doe");
      saved["email"] = "jane@example.com";
      saved["qth"] = "Austin";
      QVERIFY(store.saveQso(saved)); QCOMPARE(store.logEntries().size(), 1);
      QVERIFY(store.exportAdif(QUrl::fromLocalFile(dir.filePath("log.adi"))));
      QFile file(dir.filePath("log.adi")); QVERIFY(file.open(QIODevice::ReadOnly)); const auto adif = file.readAll();
      QVERIFY(adif.contains("<CALL:5>K1ABC")); QVERIFY(adif.contains("<MODE:4>MFSK")); QVERIFY(adif.contains("<SUBMODE:3>FT4"));
      QVERIFY(adif.contains("<QSO_DATE:8>20261015")); QVERIFY(adif.contains("<QSO_DATE_OFF:8>20261016"));
      QVERIFY(adif.contains("<FREQ:9>14.081500")); QVERIFY(adif.contains("<RST_RCVD:3>-08"));
      QVERIFY(adif.contains("<COMMENT:6>edited"));
      QVERIFY(adif.contains("<NAME:8>Jose Doe "));
      QVERIFY(adif.contains("<EMAIL:16>jane@example.com "));
      QVERIFY(adif.contains("<QTH:6>Austin "));
      QCOMPARE(store.logEntries().first().toMap().value("name"), saved.value("name"));
      QCOMPARE(StationStore::qsoAdif(store.logEntries().first().toMap()), adif);
      auto invalid = entry; invalid["ended"] = 0; QVERIFY(!store.saveQso(invalid));
    }
    StationStore reopened(nullptr, db);
    QCOMPARE(reopened.logEntries().size(), 1);
    QVERIFY(reopened.deleteQso(reopened.logEntries().first().toMap().value("id").toLongLong()));
    QCOMPARE(reopened.logEntries().size(), 0);
    // FT2 is an MFSK submode (ADIF 3.1.7).
    auto ft2 = entry; ft2["mode"] = "FT2";
    QVERIFY(reopened.saveQso(ft2));
    QVERIFY(StationStore::qsoAdif(reopened.logEntries().first().toMap()).contains("<SUBMODE:3>FT2"));
    QVERIFY(StationStore::qsoAdif(reopened.logEntries().first().toMap()).contains("<MODE:4>MFSK"));
  }

  void adifParsing() {
    // Header text, mixed-case tags, type indicators, a '<' in free text, and a cut-off last record.
    const auto records = StationStore::parseAdif(
        "Exported log <x@y> <ADIF_VER:5>3.1.4 <PROGRAMID:4>Test <eoh>\n"
        "<call:5>K1ABC<Mode:3:S>FT8 <COMMENT:9>a <b> <c> junk < text <eor>\n"
        "<CALL:5>W1XYZ <NAME:5>Jos\xC3\xA9 <eor> <CALL:5>N1ABC <NAME:4>Jos\xE9 <EOR> <CALL:50>K2");
    QCOMPARE(records.size(), 3);
    QCOMPARE(records[0].value("CALL"), QString("K1ABC"));
    QCOMPARE(records[0].value("MODE"), QString("FT8"));
    QCOMPARE(records[0].value("COMMENT"), QString("a <b> <c>"));
    QVERIFY(!records[0].contains("PROGRAMID"));
    QCOMPARE(records[1].value("NAME"), QString::fromUtf8("José"));
    QCOMPARE(records[2].value("NAME"), QString::fromUtf8("José"));
    QVERIFY(StationStore::parseAdif("<?xml version=\"1.0\"?><ADX></ADX>").isEmpty());
  }
  void adifImport() {
    QTemporaryDir dir;
    const auto path = dir.filePath("log.adi");
    auto write = [&](const QByteArray& data) {
      QFile file(path);
      return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size();
    };
    StationStore store(nullptr, dir.filePath("log.sqlite"));
    QSignalSpy broadcasts(&store, &StationStore::qsoReadyForBroadcast);
    QSignalSpy changes(&store, &StationStore::logChanged);
    QVERIFY(store.saveQso({{"call", "K1ABC"}, {"mode", "FT8"}, {"dxcc", 291},
        {"frequencyHz", 14'074'000}, {"started", utc("2026-10-16T12:00:15Z")}}));
    QVERIFY(!store.workedDxcc(29, "20m", "FT4"));  // fills the cache
    broadcasts.clear(); changes.clear();
    QVERIFY(write(
        "<EOH><CALL:5>K1ABC<QSO_DATE:8>20261016<TIME_ON:4>1200<BAND:3>20M<MODE:3>FT8<EOR>"  // logged
        "<CALL:5>K1ABC<QSO_DATE:8>20261017<TIME_ON:4>1200<BAND:3>20M<MODE:3>FT8<EOR>"
        "<CALL:8>ea8/x1yz<QSO_DATE:8>20250101<TIME_ON:6>235950<TIME_OFF:6>000020<FREQ:7>14.0815"
        "<MODE:4>MFSK<SUBMODE:3>FT4<GRIDSQUARE:4>il18<DXCC:2>29<RST_SENT:3>-10<LAT:11>N028 30.000<LON:11>W016 15.000<EOR>"
        "<CALL:4>G3XX<QSO_DATE:8>19690704<TIME_ON:4>0101<BAND:3>40m<MODE:3>SSB<SUBMODE:3>LSB<EOR>"
        "<CALL:5>K9BAD<MODE:3>FT8<EOR>"));
    const auto lookup = [](const QString& call, qint64) {
      return call.startsWith('K') ? QVariantMap{{"dxcc", 291}, {"country", "USA"}, {"continent", "NA"}}
                                  : QVariantMap{{"dxcc", 999}, {"country", "Wrong"}};
    };
    QVERIFY2(store.importAdif(QUrl::fromLocalFile(path), lookup), qPrintable(store.status()));
    QVERIFY2(store.status().startsWith("Imported 3 QSOs; 1 already in the log; 1 skipped"), qPrintable(store.status()));
    QVERIFY(broadcasts.isEmpty());
    QCOMPARE(changes.size(), 1);
    QCOMPARE(QDir(dir.filePath("backups")).entryList({"logbook-before-import-*.sqlite"}).size(), 1);
    const auto entries = store.logEntries();
    QCOMPARE(entries.size(), 4);
    QCOMPARE(entries[0].toMap().value("country").toString(), QString("USA"));
    const auto ft4 = entries[2].toMap();
    QCOMPARE(ft4.value("call").toString(), QString("EA8/X1YZ"));
    QCOMPARE(ft4.value("mode").toString(), QString("FT4"));
    QCOMPARE(ft4.value("band").toString(), QString("20m"));
    QCOMPARE(ft4.value("ended").toLongLong(), utc("2025-01-02T00:00:20Z"));
    QCOMPARE(ft4.value("lon").toDouble(), -16.25);
    // The file's entity wins over the country data.
    QCOMPARE(ft4.value("dxcc").toInt(), 29);
    QVERIFY(!ft4.contains("country"));
    QVERIFY(store.workedDxcc(29, "20m", "FT4"));
    QVERIFY(store.workedGrid("IL18", "20m", "FT4"));
    // A contact with another mode, no frequency and an old date can be edited and exported.
    auto ssb = entries[3].toMap();
    ssb["notes"] = "first contact"; ssb["frequencyHz"] = 0;
    QVERIFY2(store.saveQso(ssb), qPrintable(store.status()));
    ssb = store.logEntries().last().toMap();
    QCOMPARE(ssb.value("band").toString(), QString("40m"));
    const auto adif = StationStore::qsoAdif(ssb);
    QVERIFY(adif.contains("<MODE:3>SSB <SUBMODE:3>LSB ")); QVERIFY(!adif.contains("<FREQ:"));
    ssb["mode"] = "FT8";
    QVERIFY(store.saveQso(ssb));
    QVERIFY(!StationStore::qsoAdif(store.logEntries().last().toMap()).contains("LSB"));
    // But a new QSO still needs a known mode and a frequency.
    QVERIFY(!store.saveQso({{"call", "K1ABC"}, {"mode", "SSB"}, {"frequencyHz", 14'200'000}, {"started", 1000}}));
    QVERIFY(!store.saveQso({{"call", "K1ABC"}, {"mode", "FT8"}, {"started", 1000}}));

    // Our own export comes back without duplicates, and complete in an empty log.
    const auto exported = dir.filePath("export.adi");
    QVERIFY(store.exportAdif(QUrl::fromLocalFile(exported)));
    QVERIFY(store.importAdif(QUrl::fromLocalFile(exported)));
    QVERIFY2(store.status().startsWith("Imported 0 QSOs; 4 already"), qPrintable(store.status()));
    StationStore other(nullptr, dir.filePath("other/log.sqlite"));
    QVERIFY(other.importAdif(QUrl::fromLocalFile(exported)));
    QCOMPARE(other.logEntries().size(), 4);
    QVERIFY(other.exportAdif(QUrl::fromLocalFile(path)));
    QFile first(exported), second(path);
    QVERIFY(first.open(QIODevice::ReadOnly)); QVERIFY(second.open(QIODevice::ReadOnly));
    QCOMPARE(second.readAll(), first.readAll());

    second.close();
    QVERIFY(write("not a log"));
    QVERIFY(!store.importAdif(QUrl::fromLocalFile(path)));
    QVERIFY(!store.importAdif(QUrl::fromLocalFile(dir.filePath("missing.adi"))));
  }
  void logbookBackups() {
    QTemporaryDir dir;
    const auto db = dir.filePath("log.sqlite");
    const QDir backups(dir.filePath("backups"));
    const auto today = "logbook-" + QDateTime::currentDateTimeUtc().toString("yyyy-MM-dd") + ".sqlite";
    const QVariantMap qso{{"call", "K1ABC"}, {"mode", "FT8"}, {"frequencyHz", 14'074'000},
                          {"started", utc("2026-10-16T12:00:00Z")}};
    StationStore store(nullptr, db);
    QVERIFY(store.backupDaily());
    QVERIFY(!backups.exists());  // an empty log is not backed up
    QVERIFY(store.saveQso(qso));
    QVERIFY(QDir().mkpath(backups.path()));
    for (int day = 1; day <= 12; ++day) {
      QFile old(backups.filePath(QString("logbook-2020-01-%1.sqlite").arg(day, 2, 10, QChar('0'))));
      QVERIFY(old.open(QIODevice::WriteOnly));
    }
    QFile import(backups.filePath("logbook-before-import-2020-01-01-000000.sqlite"));
    QVERIFY(import.open(QIODevice::WriteOnly));
    QVERIFY2(store.backupDaily(), qPrintable(store.status()));
    const auto kept = backups.entryList({"logbook-2*.sqlite"}, QDir::Files, QDir::Name);
    QCOMPARE(kept.size(), 10);
    QCOMPARE(kept.first(), QString("logbook-2020-01-04.sqlite"));
    QCOMPARE(kept.last(), today);
    QVERIFY(import.exists());
    QVERIFY(store.backupDaily());  // once a day
    StationStore restored(nullptr, backups.filePath(today));
    QCOMPARE(restored.logEntries().size(), 1);
    QCOMPARE(restored.logEntries().first().toMap().value("call").toString(), QString("K1ABC"));
    // Nothing is imported when the log cannot be backed up first.
    QTemporaryDir blocked;
    StationStore unsafe(nullptr, blocked.filePath("log.sqlite"));
    QVERIFY(unsafe.saveQso(qso));
    QFile inTheWay(blocked.filePath("backups")); QVERIFY(inTheWay.open(QIODevice::WriteOnly));
    QFile adif(blocked.filePath("log.adi")); QVERIFY(adif.open(QIODevice::WriteOnly));
    adif.write("<CALL:5>W1XYZ<QSO_DATE:8>20261016<TIME_ON:4>1200<BAND:3>20M<MODE:3>FT8<EOR>"); adif.close();
    QVERIFY(!unsafe.importAdif(QUrl::fromLocalFile(adif.fileName())));
    QCOMPARE(unsafe.logEntries().size(), 1);
  }
  void largeAdifImport() {
    const int count = qEnvironmentVariableIntValue("SHDIGI_ADIF_TEST_COUNT");
    if (count <= 0) QSKIP("Set SHDIGI_ADIF_TEST_COUNT to time a large import");
    QTemporaryDir dir;
    QFile file(dir.filePath("log.adi")); QVERIFY(file.open(QIODevice::WriteOnly));
    const auto start = QDateTime::fromMSecsSinceEpoch(utc("2010-01-01T00:00:00Z"), QTimeZone::UTC);
    for (int i = 0; i < count; ++i) {
      const auto time = start.addSecs(i * 900LL);
      const auto call = QString("K%1AB%2").arg(i % 10).arg(QChar('A' + i % 26)).toLatin1();
      file.write("<CALL:" + QByteArray::number(call.size()) + ">" + call + "<QSO_DATE:8>" + time.toString("yyyyMMdd").toLatin1() +
                 "<TIME_ON:6>" + time.toString("HHmmss").toLatin1() + "<FREQ:6>14.074<MODE:3>FT8<GRIDSQUARE:4>FN20<RST_SENT:3>-10<RST_RCVD:3>-12<NAME:4>Jane<QTH:8>Anywhere<EOR>\n");
    }
    file.close();
    CountryDatabase countries;
    StationStore store(nullptr, dir.filePath("log.sqlite"));
    QElapsedTimer timer; timer.start();
    QVERIFY(store.importAdif(QUrl::fromLocalFile(file.fileName()), [&](const QString& call, qint64 at) { return countries.lookup(call, at); }));
    qInfo() << store.status() << "in" << timer.restart() << "ms";
    QVERIFY(store.backupDaily()); qInfo() << "backup" << timer.restart() << "ms";
    QVERIFY(store.workedDxcc(291, "20m", "FT8")); qInfo() << "entities" << timer.restart() << "ms";
    QCOMPARE(store.logEntries().size(), 1000); qInfo() << "entries" << timer.restart() << "ms";
    QVERIFY(store.saveQso({{"call", "W1XYZ"}, {"mode", "FT8"}, {"dxcc", 291}, {"frequencyHz", 14'074'000}, {"started", utc("2026-10-16T12:00:00Z")}}));
    QVERIFY(store.workedDxcc(291, "20m", "FT8")); qInfo() << "save and check" << timer.restart() << "ms";
  }

  void qrzSettingsPersistAcrossSessions() {
    {
      StationStore store(nullptr, ":memory:");
      QVERIFY(store.configureQrz(true, "persist-user", "persist-pass"));
    }
    {
      StationStore reopened(nullptr, ":memory:");
      QVERIFY(reopened.qrzEnabled());
      QCOMPARE(reopened.qrzUsername(), QString("persist-user"));
      QVERIFY(reopened.configureQrz(false, "persist-user", {}));
    }
    StationStore disabled(nullptr, ":memory:");
    QVERIFY(!disabled.qrzEnabled());
  }

  void qrzEnrichesSavedQsoBeforeBroadcast() {
    QrzNetwork network;
    network.responses << "<QRZDatabase><Session><Key>old</Key></Session></QRZDatabase>"
                      << "<QRZDatabase><Session><Error>Session Timeout</Error></Session></QRZDatabase>"
                      << "<QRZDatabase><Session><Key>new</Key></Session></QRZDatabase>"
                      << "<QRZDatabase xmlns=\"http://xmldata.qrz.com\">"
                         "<Callsign><call>K1ABC</call><fname>Jane</fname><name>Doe</name>"
                         "<email>jane@example.com</email><addr1>1 Main St</addr1>"
                         "<addr2>Somewhere &amp; East</addr2><state>ct</state><zip>06111</zip>"
                         "<country>United States</country><dxcc>291</dxcc><county>Hartford</county>"
                         "<lat>41.714900</lat><lon>-72.727000</lon><grid>fn20pr</grid>"
                         "<cqzone>5</cqzone><ituzone>8</ituzone><url>https://example.com/k1abc</url>"
                         "<qslmgr>LOTW</qslmgr><bio>ignored</bio></Callsign>"
                         "<Session><Key>new</Key></Session></QRZDatabase>"
                      << "<QRZDatabase><Session><Key>new</Key><Error>Callsign not found</Error></Session></QRZDatabase>"
                      << "<QRZDatabase><Callsign><call>K3ABC</call><fname>Pat</fname><name>Roe</name>"
                         "<addr2>Home Town</addr2><state>PA</state><grid>FN10aa</grid><cqzone>5</cqzone>"
                         "</Callsign><Session><Key>new</Key></Session></QRZDatabase>"
                      << "<QRZDatabase><Callsign><call>K4ABC</call><fname>Lee</fname>"
                         "<addr2>Home Town</addr2><grid>EM73aa</grid><cqzone>5</cqzone>"
                         "</Callsign><Session><Key>new</Key></Session></QRZDatabase>";
    StationStore store(nullptr, ":memory:", &network);
    QSignalSpy broadcasts(&store, &StationStore::qsoReadyForBroadcast);
    QVERIFY(store.configureQrz(true, "  test-user ", "p+&;"));
    QVariantMap qso{{"eventKey", "qrz-test"}, {"call", "k1abc"}, {"mode", "FT8"},
                   {"frequencyHz", 14'074'000}, {"started", utc("2026-10-16T12:00:00Z")},
                   {"grid", "FN20"}, {"dxcc", 291}, {"cqZone", 5}, {"continent", "NA"}};
    QVERIFY(store.saveQso(qso));
    QCOMPARE(store.logEntries().size(), 1);
    QVERIFY(broadcasts.isEmpty());
    auto edit = store.logEntries().first().toMap();
    edit["name"] = "Jane (on air)";
    QVERIFY(store.saveQso(edit));
    QTRY_COMPARE(broadcasts.size(), 1);
    QCOMPARE(network.requests, (QList<QByteArray>{
        "username=test-user&password=p%2B%26%3B&agent=shDigital", "s=old&callsign=K1ABC",
        "username=test-user&password=p%2B%26%3B&agent=shDigital", "s=new&callsign=K1ABC"}));
    const auto sent = broadcasts.first().first().toMap();
    QCOMPARE(sent.value("name").toString(), QString("Jane (on air)"));
    QCOMPARE(sent.value("grid").toString(), QString("FN20PR"));
    QCOMPARE(sent.value("email").toString(), QString("jane@example.com"));
    QCOMPARE(sent.value("qth").toString(), QString("Somewhere & East"));
    QCOMPARE(sent.value("state").toString(), QString("CT"));
    QCOMPARE(sent.value("county").toString(), QString("Hartford"));
    QCOMPARE(sent.value("cqz").toInt(), 5);
    QCOMPARE(sent.value("ituz").toInt(), 8);
    QCOMPARE(sent.value("web").toString(), QString("https://example.com/k1abc"));
    QCOMPARE(sent.value("qslVia").toString(), QString("LOTW"));
    QCOMPARE(sent.value("address").toString(),
             QString("1 Main St\r\nSomewhere & East, CT 06111\r\nUnited States"));
    QCOMPARE(store.logEntries().first().toMap().value("email"), sent.value("email"));
    const auto adif = StationStore::qsoAdif(sent);
    for (const char* expected : {"<NAME:13>Jane (on air) ", "<GRIDSQUARE:6>FN20PR ",
             "<EMAIL:16>jane@example.com ", "<QTH:16>Somewhere & East ", "<STATE:2>CT ",
             "<CNTY:11>CT,Hartford ", "<LAT:11>N041 42.894 ", "<LON:11>W072 43.620 ",
             "<CQZ:1>5 ", "<ITUZ:1>8 ", "<CONT:2>NA ", "<WEB:25>https://example.com/k1abc ",
             "<QSL_VIA:4>LOTW ", "<ADDRESS:52>1 Main St\r\nSomewhere & East, CT 06111\r\nUnited States ",
             "<DXCC:3>291 "})
      QVERIFY2(adif.contains(expected), expected);
    QVERIFY(!adif.contains("ignored"));
    // Editing a logged QSO neither repeats the lookup nor drops QRZ details.
    const auto requestCount = network.requests.size();
    auto edited = store.logEntries().first().toMap();
    edited.remove("county");
    edited["notes"] = "edited";
    QVERIFY(store.saveQso(edited));
    QCOMPARE(network.requests.size(), requestCount);
    QCOMPARE(store.logEntries().first().toMap().value("county").toString(), QString("Hartford"));

    qso["eventKey"] = "qrz-missing";
    qso["call"] = "K2ABC";
    QVERIFY(store.saveQso(qso));
    QTRY_COMPARE(broadcasts.size(), 2);
    QCOMPARE(network.requests.last(), QByteArray("s=new&callsign=K2ABC"));
    QCOMPARE(broadcasts.last().first().toMap().value("call").toString(), QString("K2ABC"));
    QVERIFY(!broadcasts.last().first().toMap().contains("email"));
    QCOMPARE(store.logEntries().size(), 2);

    // A portable station is not at its QRZ home: keep personal details only.
    qso["eventKey"] = "qrz-portable";
    qso["call"] = "K3ABC/P";
    qso["grid"] = "";
    QVERIFY(store.saveQso(qso));
    QTRY_COMPARE(broadcasts.size(), 3);
    auto portable = broadcasts.last().first().toMap();
    QCOMPARE(portable.value("name").toString(), QString("Pat Roe"));
    QVERIFY(portable.value("grid").toString().isEmpty());
    QVERIFY(!portable.contains("qth"));
    QVERIFY(!portable.contains("cqz"));

    // An on-air grid outside the QRZ grid also means a different location.
    qso["eventKey"] = "qrz-elsewhere";
    qso["call"] = "K4ABC";
    qso["grid"] = "FN20";
    QVERIFY(store.saveQso(qso));
    QTRY_COMPARE(broadcasts.size(), 4);
    auto elsewhere = broadcasts.last().first().toMap();
    QCOMPARE(elsewhere.value("name").toString(), QString("Lee"));
    QCOMPARE(elsewhere.value("grid").toString(), QString("FN20"));
    QVERIFY(!elsewhere.contains("qth"));
    QVERIFY(!StationStore::qsoAdif(elsewhere).contains("<QTH:"));
  }
};
int main(int argc, char** argv) {
  // Never read or write the real keychain, even when run outside ctest.
  qputenv("SHDIGI_SECRET_STORE", "memory");
  QCoreApplication app(argc, argv);
  StationServicesTests tests;
  QTEST_SET_MAIN_SOURCE_PATH
  return QTest::qExec(&tests, argc, argv);
}
#include "StationServicesTests.moc"
