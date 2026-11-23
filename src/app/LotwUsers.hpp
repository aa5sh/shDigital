// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDate>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>

// ARRL's public LoTW user activity list: callsign and date of last upload.
class LotwUsers final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString status READ status NOTIFY changed)
 public:
  explicit LotwUsers(QObject* parent = nullptr, QNetworkAccessManager* network = nullptr);
  QString status() const { return status_; }
  // True when the call uploaded to LoTW within the last year.
  [[nodiscard]] bool active(const QString& call, const QDate& today = QDate::currentDate()) const;
  void updateIfNeeded();
  void update();
  bool load(const QByteArray& csv);
  static QHash<QString, QDate> parse(const QByteArray& csv);
 signals:
  void changed();
 private:
  QString cachePath() const;
  void install(QHash<QString, QDate> users);
  QHash<QString, QDate> users_;
  QString status_{QStringLiteral("LoTW user list not loaded")};
  QNetworkAccessManager* network_;
  bool updating_{};
};
