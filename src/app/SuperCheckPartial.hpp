// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>

// The Super Check Partial database (MASTER.SCP): callsigns active in
// contests, used to tell real calls from decoding errors in CW/RTTY text.
// Downloaded on first use and refreshed weekly.
class SuperCheckPartial final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString status READ status NOTIFY changed)
 public:
  explicit SuperCheckPartial(QObject* parent = nullptr, QNetworkAccessManager* network = nullptr);
  QString status() const { return status_; }
  [[nodiscard]] bool loaded() const { return !calls_.isEmpty(); }
  // True when the call, or its base call without portable parts, is listed.
  [[nodiscard]] bool contains(const QString& call) const;
  void updateIfNeeded();
  void update();
  bool load(const QByteArray& scp);
  static QSet<QString> parse(const QByteArray& scp);
 signals:
  void changed();
 private:
  QString cachePath() const;
  QSet<QString> calls_;
  QString status_{QStringLiteral("Super Check Partial not loaded")};
  QNetworkAccessManager* network_;
  bool updating_{};
};
