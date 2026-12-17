// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QObject>
#include <QDate>
#include <QHash>
#include <QNetworkAccessManager>
#include <QQueue>
#include <QSet>
#include <QSqlDatabase>
#include <QVariantList>
#include <QVariantMap>
#include <QUrl>
#include <functional>
#include <memory>
#include <optional>

#include "QrzLogbook.hpp"

class StationStore final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
  Q_PROPERTY(QVariantMap activeProfile READ activeProfile NOTIFY profilesChanged)
  Q_PROPERTY(QVariantList logEntries READ logEntries NOTIFY logChanged)
  Q_PROPERTY(QString status READ status NOTIFY statusChanged)
  Q_PROPERTY(bool autoLog READ autoLog WRITE setAutoLog NOTIFY logChanged)
  Q_PROPERTY(bool qrzEnabled READ qrzEnabled NOTIFY qrzSettingsChanged)
  Q_PROPERTY(QString qrzUsername READ qrzUsername NOTIFY qrzSettingsChanged)
  Q_PROPERTY(QString qrzStatus READ qrzStatus NOTIFY qrzStatusChanged)
  Q_PROPERTY(QrzLogbook* qrzLogbook READ qrzLogbook CONSTANT)
 public:
  explicit StationStore(QObject* parent = nullptr, const QString& databasePath = {},
                        QNetworkAccessManager* qrzNetwork = nullptr);
  ~StationStore() override;
  static QVariantMap migrateProfile(QVariantMap profile);
  QVariantList profiles() const;
  QVariantMap activeProfile() const;
  QVariantList logEntries() const;
  QString status() const { return status_; }
  bool autoLog() const;
  void setAutoLog(bool value);
  bool qrzEnabled() const { return !qrzPassword_.isEmpty(); }
  QString qrzUsername() const { return qrzUsername_; }
  QString qrzStatus() const { return qrzStatus_; }
  QrzLogbook* qrzLogbook() const { return qrzLogbook_.get(); }
  static QString qrzPasswordKey() { return QStringLiteral("qrz/password"); }
  Q_INVOKABLE bool configureQrz(bool enabled, const QString& username, const QString& password);
  Q_INVOKABLE QString saveProfile(QVariantMap profile);
  Q_INVOKABLE bool deleteProfile(const QString& id);
  bool activateProfile(const QString& id);
  Q_INVOKABLE bool saveQso(QVariantMap entry);
  Q_INVOKABLE bool deleteQso(qint64 id);
  Q_INVOKABLE bool exportAdif(const QUrl& file);
  // iPad: writes the logbook to a temporary .adi file and opens the share sheet.
  Q_INVOKABLE bool shareAdif();
  // Adds the QSOs in an ADIF (.adi) file that are not in the log yet, after
  // backing the logbook up. They are neither looked up on QRZ nor broadcast.
  using CountryLookup = std::function<QVariantMap(const QString& call, qint64 utcMilliseconds)>;
  bool importAdif(const QUrl& file, const CountryLookup& lookup = {});
  static QList<QHash<QString, QString>> parseAdif(const QByteArray& data);
  // Copies the logbook to backups/ beside it, once per UTC day.
  bool backupDaily();
  static bool validCallsign(const QString& call);
  static QByteArray qsoAdif(const QVariantMap& entry);
  // The same without the file header.
  static QByteArray qsoAdifRecord(const QVariantMap& entry);
  static QByteArray adifFileHeader();
  Q_INVOKABLE bool worked(const QString& call, const QString& band, const QString& mode) const;
  bool workedDxcc(int dxcc, const QString& band, const QString& mode) const;
  bool workedGrid(const QString& grid, const QString& band, const QString& mode) const;
  bool workedOnUtcDate(const QString& call, const QString& band, const QString& mode,
                       const QDate& date) const;
  static QString bandForFrequency(quint64 frequencyHz);
  // QSO fields filled from QRZ; kept when a QSO is saved again without them.
  static const QStringList& qrzFields();
 signals:
  void profilesChanged();
  void logChanged();
  void qsoReadyForBroadcast(const QVariantMap& entry);
  void statusChanged();
  void qrzSettingsChanged();
  void qrzStatusChanged();
 private:
  struct QrzJob { QString key; QString call; };
  bool fail(const QString& message);
  std::optional<QByteArray> adifExportData();
  bool backup(const QString& name, const QString& pattern, int keep);
  void clearWorkedCaches();
  void noteWorked(const QVariantMap& entry);
  bool writeProfiles(QVariantList profiles);
  static QString passwordKey(const QString& profileId);
  void queueQrz(const QVariantMap& entry);
  void requestQrz(bool retry = false);
  void finishQrz(const QString& status);
  void setQrzStatus(const QString& status);
  QString applyQrz(const QrzJob& job, const QVariantMap& fields);
  void broadcastPendingQso(const QString& key);
  QSqlDatabase db_;
  QString connectionName_;
  QString status_;
  mutable QHash<QString, QSet<int>> workedDxccCache_;
  mutable QHash<QString, QSet<QString>> workedGridCache_;
  QNetworkAccessManager* qrzNetwork_;
  QQueue<QrzJob> qrzJobs_;
  QSet<QString> qrzPendingBroadcasts_;
  QString qrzUsername_;
  QString qrzPassword_;
  QString qrzKey_;
  QString qrzStatus_;
  QNetworkReply* qrzReply_ = nullptr;
  std::unique_ptr<QrzLogbook> qrzLogbook_;
};
