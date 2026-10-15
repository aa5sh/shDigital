// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <QObject>
#include <QHash>
#include <QNetworkAccessManager>
#include <QVariantMap>
#include <QVector>

class CountryDatabase final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString status READ status NOTIFY changed)
  Q_PROPERTY(bool updating READ updating NOTIFY changed)
  Q_PROPERTY(QString apiKey READ apiKey WRITE setApiKey NOTIFY changed)
  Q_PROPERTY(int revision READ revision NOTIFY changed)
 public:
  explicit CountryDatabase(QObject* parent = nullptr);
  QString status() const { return status_; }
  bool updating() const { return updating_; }
  int revision() const { return revision_; }
  QString apiKey() const;
  void setApiKey(const QString& key);
  Q_INVOKABLE QVariantMap lookup(const QString& callsign, qint64 utcMilliseconds = 0) const;
  Q_INVOKABLE void update();
  void updateIfNeeded();
  Q_INVOKABLE bool importFile(const QUrl& file);
  bool loadXml(const QByteArray& xml, QString* error = nullptr);
  bool loadCsv(const QByteArray& csv);
  static QByteArray unpack(const QByteArray& data, QString* error = nullptr);
 signals:
  void changed();
 private:
  struct Rule { QString call; int entity{}; qint64 start{}, end{}; bool invalid{}; };
  bool install(const QByteArray& data);
  QString cachePath() const;
  QHash<int, QVariantMap> entities_;
  QHash<QString, QVector<Rule>> exact_, prefixes_;
  QString status_{"Country data unavailable"};
  bool updating_{};
  int revision_{};
  QNetworkAccessManager network_;
};
