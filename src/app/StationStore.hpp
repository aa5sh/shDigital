// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <QObject>
#include <QDate>
#include <QHash>
#include <QSet>
#include <QSqlDatabase>
#include <QVariantList>
#include <QVariantMap>
#include <QUrl>

class StationStore final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantList profiles READ profiles NOTIFY profilesChanged)
  Q_PROPERTY(QVariantMap activeProfile READ activeProfile NOTIFY profilesChanged)
  Q_PROPERTY(QVariantList logEntries READ logEntries NOTIFY logChanged)
  Q_PROPERTY(QString status READ status NOTIFY statusChanged)
  Q_PROPERTY(bool autoLog READ autoLog WRITE setAutoLog NOTIFY logChanged)
 public:
  explicit StationStore(QObject* parent = nullptr, const QString& databasePath = {});
  ~StationStore() override;
  static QVariantMap migrateProfile(QVariantMap profile);
  QVariantList profiles() const;
  QVariantMap activeProfile() const;
  QVariantList logEntries() const;
  QString status() const { return status_; }
  bool autoLog() const;
  void setAutoLog(bool value);
  Q_INVOKABLE QString saveProfile(QVariantMap profile);
  Q_INVOKABLE bool deleteProfile(const QString& id);
  bool activateProfile(const QString& id);
  Q_INVOKABLE bool saveQso(QVariantMap entry);
  Q_INVOKABLE bool deleteQso(qint64 id);
  Q_INVOKABLE bool exportAdif(const QUrl& file);
  Q_INVOKABLE bool worked(const QString& call, const QString& band, const QString& mode) const;
  bool workedDxcc(int dxcc, const QString& band, const QString& mode) const;
  bool workedOnUtcDate(const QString& call, const QString& band, const QString& mode,
                       const QDate& date) const;
  static QString bandForFrequency(quint64 frequencyHz);
 signals:
  void profilesChanged();
  void logChanged();
  void qsoAdded(const QVariantMap& entry);
  void statusChanged();
 private:
  bool fail(const QString& message);
  bool writeProfiles(const QVariantList& profiles);
  QSqlDatabase db_;
  QString connectionName_;
  QString status_;
  mutable QHash<QString, QSet<int>> workedDxccCache_;
};
