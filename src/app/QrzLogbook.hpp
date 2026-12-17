// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSaveFile>
#include <QSqlDatabase>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <memory>

// The QRZ.com Logbook API: sends logged QSOs to the user's QRZ logbook and
// downloads that logbook as ADIF. QSOs waiting to be sent are kept in the
// logbook database, so they survive being offline or a restart.
class QrzLogbook final : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool hasKey READ hasKey NOTIFY settingsChanged)
  Q_PROPERTY(bool autoUpload READ autoUpload NOTIFY settingsChanged)
  Q_PROPERTY(int waiting READ waiting NOTIFY changed)
  Q_PROPERTY(int refused READ refused NOTIFY changed)
  Q_PROPERTY(QString refusedText READ refusedText NOTIFY changed)
  Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
  Q_PROPERTY(QString status READ status NOTIFY changed)
 public:
  // `held` is true for a QSO that is not ready to send yet (its QRZ lookup runs).
  QrzLogbook(const QSqlDatabase& db, QNetworkAccessManager* network,
             std::function<bool(const QString& eventKey)> held, QObject* parent = nullptr);
  ~QrzLogbook() override;
  static QString apiKeyKey() { return QStringLiteral("qrz/logbookKey"); }

  bool hasKey() const { return !key_.isEmpty(); }
  bool autoUpload() const { return autoUpload_; }
  int waiting() const { return waiting_; }
  int refused() const { return refused_; }
  QString refusedText() const { return refusedText_; }
  bool downloading() const { return file_ != nullptr; }
  QString status() const { return status_; }

  // An empty key keeps the saved one.
  Q_INVOKABLE bool configure(bool autoUpload, const QString& key);
  Q_INVOKABLE void removeKey();
  // Queues every QSO in the log that has not been sent.
  Q_INVOKABLE void uploadAll();
  // Sends refused QSOs again, and waiting ones without further delay.
  Q_INVOKABLE void retry();
  // Saves the whole QRZ logbook; on iPad `file` is ignored and the share sheet opens.
  Q_INVOKABLE bool download(const QUrl& file = {});
  Q_INVOKABLE void cancelDownload();

  void qsoLogged(const QString& eventKey);
  void qsoEdited(const QString& eventKey);
  void qsoDeleted(const QString& eventKey);
  // Sends the next waiting QSO, if nothing prevents it.
  void sendNext();

  struct Response {
    QHash<QString, QString> fields;  // names in upper case, without ADIF
    QByteArray adif;
    bool valid() const { return fields.contains(QStringLiteral("RESULT")); }
    QString result() const { return fields.value(QStringLiteral("RESULT")).toUpper(); }
    QString reason() const { return fields.value(QStringLiteral("REASON")); }
  };
  static Response parse(const QByteArray& body);
 signals:
  void settingsChanged();
  void changed();
 private:
  QNetworkReply* post(const QList<QPair<QByteArray, QByteArray>>& form, int timeoutMs);
  void checkKey();
  void finishUpload(const QString& eventKey, const QString& call, QNetworkReply* reply);
  void retryLater();
  void fetchPage();
  void finishPage(QNetworkReply* reply);
  void endDownload(const QString& status);
  void setState(const QString& eventKey, int state, const QString& reason = {});
  void refresh();
  void setStatus(const QString& status);
  void stopUpload();

  QSqlDatabase db_;
  QNetworkAccessManager* network_;
  std::function<bool(const QString&)> held_;
  QString key_;
  bool autoUpload_ = false;
  bool paused_ = false;  // QRZ refused the key; wait for the user
  int waiting_ = 0;
  int refused_ = 0;
  QString refusedText_;
  QString status_;
  QNetworkReply* upload_ = nullptr;
  QTimer retryTimer_;
  int failures_ = 0;

  std::unique_ptr<QSaveFile> file_;
  QNetworkReply* fetch_ = nullptr;
  qint64 afterLogId_ = 0;
  qint64 received_ = 0;
  qint64 expected_ = 0;
};
