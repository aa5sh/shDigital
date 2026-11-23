// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/MacroExpander.hpp"

#include <QObject>
#include <QString>
#include <QVariantList>

// Operator state for keyboard modes (CW, RTTY): the contact being worked,
// the next serial number, and the macro sets. Persisted in QSettings.
class KeyboardOperator final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString call READ call WRITE setCall NOTIFY qsoChanged)
  Q_PROPERTY(QString name READ name WRITE setName NOTIFY qsoChanged)
  Q_PROPERTY(QString reportSent READ reportSent WRITE setReportSent NOTIFY qsoChanged)
  Q_PROPERTY(QString reportReceived READ reportReceived WRITE setReportReceived NOTIFY qsoChanged)
  Q_PROPERTY(QString exchange READ exchange WRITE setExchange NOTIFY qsoChanged)
  Q_PROPERTY(int serial READ serial WRITE setSerial NOTIFY serialChanged)
  Q_PROPERTY(QString myName READ myName WRITE setMyName NOTIFY settingsChanged)
  Q_PROPERTY(int cwSpeed READ cwSpeed WRITE setCwSpeed NOTIFY settingsChanged)
  Q_PROPERTY(QVariantList cwMacros READ cwMacros NOTIFY macrosChanged)
  Q_PROPERTY(QVariantList rttyMacros READ rttyMacros NOTIFY macrosChanged)
  Q_PROPERTY(QStringList tokens READ tokens CONSTANT)

 public:
  static constexpr int kMacroCount = 8;

  explicit KeyboardOperator(QObject* parent = nullptr);

  [[nodiscard]] QString call() const { return call_; }
  [[nodiscard]] QString name() const { return name_; }
  [[nodiscard]] QString reportSent() const { return reportSent_; }
  [[nodiscard]] QString reportReceived() const { return reportReceived_; }
  [[nodiscard]] QString exchange() const { return exchange_; }
  [[nodiscard]] int serial() const { return serial_; }
  [[nodiscard]] QString myName() const { return myName_; }
  [[nodiscard]] int cwSpeed() const { return cwSpeed_; }
  [[nodiscard]] QVariantList cwMacros() const { return cwMacros_; }
  [[nodiscard]] QVariantList rttyMacros() const { return rttyMacros_; }
  [[nodiscard]] QStringList tokens() const;
  // When the current contact started: the first time a call was entered.
  [[nodiscard]] qint64 qsoStartedMs() const { return qsoStartedMs_; }
  [[nodiscard]] bool serialSent() const { return serialSent_; }

  void setCall(const QString& call);
  void setName(const QString& name);
  void setReportSent(const QString& report);
  void setReportReceived(const QString& report);
  void setExchange(const QString& exchange);
  void setSerial(int serial);
  void setMyName(const QString& name);
  void setCwSpeed(int wpm);

  // Puts a word picked from decoded text into the call field when it looks
  // like a callsign. Returns whether it was taken.
  Q_INVOKABLE bool captureCall(const QString& word);
  Q_INVOKABLE void resetSerial() { setSerial(1); }
  // Clears the contact fields (not the sent report or serial).
  Q_INVOKABLE void clearQso();
  // mode: "CW" or "RTTY". Each macro is {label, text}.
  Q_INVOKABLE void saveMacros(const QString& mode, const QVariantList& macros);
  Q_INVOKABLE void restoreDefaultMacros(const QString& mode);
  [[nodiscard]] Q_INVOKABLE QVariantList defaultMacros(const QString& mode) const;

  [[nodiscard]] shdigi::MacroContext context(const QString& myCall, const QString& myGrid) const;
  [[nodiscard]] QString macroText(const QString& mode, int index) const;
  // Called after sending text that used {NR}/{CUTNR}; logged as STX.
  void noteSerialSent() { serialSent_ = true; }
  // After a contact is logged: next serial, clear the contact.
  void completeQso();

  static bool looksLikeCallsign(const QString& text);

 signals:
  void qsoChanged();
  void serialChanged();
  void settingsChanged();
  void macrosChanged();

 private:
  void saveQsoFields() const;

  QString call_, name_, reportSent_{QStringLiteral("599")}, reportReceived_, exchange_;
  int serial_{1};
  QString myName_;
  int cwSpeed_{22};
  QVariantList cwMacros_, rttyMacros_;
  qint64 qsoStartedMs_{0};
  bool serialSent_{false};
};
