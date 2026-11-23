// SPDX-License-Identifier: GPL-3.0-or-later
#include "KeyboardOperator.hpp"

#include <QDateTime>
#include <QRegularExpression>
#include <QSettings>
#include <QVariantMap>

#include <algorithm>

namespace {

QVariantMap macro(const QString& label, const QString& text) {
  return {{QStringLiteral("label"), label}, {QStringLiteral("text"), text}};
}

QVariantList normalized(const QVariantList& macros, const QVariantList& defaults) {
  QVariantList out;
  for (int i = 0; i < KeyboardOperator::kMacroCount; ++i) {
    const auto source = i < macros.size() ? macros[i].toMap() : defaults.value(i).toMap();
    out << macro(source.value(QStringLiteral("label")).toString().trimmed().left(12),
                 source.value(QStringLiteral("text")).toString().trimmed().left(240));
  }
  return out;
}

}  // namespace

KeyboardOperator::KeyboardOperator(QObject* parent) : QObject(parent) {
  QSettings settings;
  settings.beginGroup(QStringLiteral("keyboard"));
  myName_ = settings.value(QStringLiteral("myName")).toString();
  cwSpeed_ = std::clamp(settings.value(QStringLiteral("cwSpeed"), 22).toInt(), 5, 60);
  serial_ = std::max(1, settings.value(QStringLiteral("serial"), 1).toInt());
  reportSent_ = settings.value(QStringLiteral("reportSent"), QStringLiteral("599")).toString();
  cwMacros_ = normalized(settings.value(QStringLiteral("cwMacros")).toList(), defaultMacros(QStringLiteral("CW")));
  rttyMacros_ = normalized(settings.value(QStringLiteral("rttyMacros")).toList(), defaultMacros(QStringLiteral("RTTY")));
}

QStringList KeyboardOperator::tokens() const {
  return {QStringLiteral("{MYCALL}"), QStringLiteral("{MYGRID}"), QStringLiteral("{MYNAME}"),
          QStringLiteral("{CALL}"), QStringLiteral("{NAME}"), QStringLiteral("{RST}"),
          QStringLiteral("{RSTR}"), QStringLiteral("{EXCH}"), QStringLiteral("{NR}"),
          QStringLiteral("{CUTNR}"), QStringLiteral("{LOG}")};
}

QVariantList KeyboardOperator::defaultMacros(const QString& mode) const {
  if (mode == QStringLiteral("RTTY")) {
    return {macro("CQ", "CQ CQ CQ DE {MYCALL} {MYCALL} {MYCALL} PSE K"),
            macro("Answer", "{CALL} DE {MYCALL} {MYCALL} K"),
            macro("Report", "{CALL} DE {MYCALL} TNX FER CALL UR RST {RST} {RST} NAME {MYNAME} {MYNAME} QTH {MYGRID} HW? {CALL} DE {MYCALL} K"),
            macro("Contest", "{CALL} {RST} {NR} {NR}"),
            macro("TU", "TU {CALL} 73 DE {MYCALL} SK {LOG}"),
            macro("Again?", "AGN AGN"),
            macro("My call", "{MYCALL} {MYCALL}"),
            macro("QRZ?", "QRZ? DE {MYCALL} K")};
  }
  return {macro("CQ", "CQ CQ CQ DE {MYCALL} {MYCALL} K"),
          macro("Answer", "{CALL} DE {MYCALL} {MYCALL} K"),
          macro("Report", "{CALL} DE {MYCALL} TNX FER CALL UR {RST} {RST} <BT> NAME {MYNAME} {MYNAME} <BT> HW? {CALL} DE {MYCALL} <KN>"),
          macro("Contest", "{CALL} 5NN {CUTNR}"),
          macro("TU", "TU {CALL} 73 DE {MYCALL} <SK> {LOG}"),
          macro("Again?", "AGN?"),
          macro("My call", "{MYCALL}"),
          macro("QRZ?", "QRZ? DE {MYCALL} K")};
}

void KeyboardOperator::saveMacros(const QString& mode, const QVariantList& macros) {
  auto& target = mode == QStringLiteral("RTTY") ? rttyMacros_ : cwMacros_;
  target = normalized(macros, defaultMacros(mode));
  QSettings().setValue(mode == QStringLiteral("RTTY") ? QStringLiteral("keyboard/rttyMacros")
                                                      : QStringLiteral("keyboard/cwMacros"),
                       target);
  emit macrosChanged();
}

void KeyboardOperator::restoreDefaultMacros(const QString& mode) {
  saveMacros(mode, defaultMacros(mode));
}

QString KeyboardOperator::macroText(const QString& mode, const int index) const {
  const auto& macros = mode == QStringLiteral("RTTY") ? rttyMacros_ : cwMacros_;
  return macros.value(index).toMap().value(QStringLiteral("text")).toString();
}

bool KeyboardOperator::looksLikeCallsign(const QString& text) {
  // Prefix (letters and digits, optional /portable parts) with at least one
  // digit and one letter, e.g. K1ABC, VE3/G4ABC, AA5SH/P.
  static const QRegularExpression pattern(
      QStringLiteral("^(?:[A-Z0-9]{1,4}/)?[A-Z0-9]{1,3}[0-9][A-Z0-9]{0,3}[A-Z](?:/[A-Z0-9]{1,4})?$"));
  const auto upper = text.trimmed().toUpper();
  return upper.size() >= 3 && upper.size() <= 15 && pattern.match(upper).hasMatch();
}

bool KeyboardOperator::captureCall(const QString& word) {
  QString candidate = word.trimmed().toUpper();
  // Drop punctuation a decoder may leave attached.
  while (!candidate.isEmpty() && !candidate.back().isLetterOrNumber()) candidate.chop(1);
  while (!candidate.isEmpty() && !candidate.front().isLetterOrNumber()) candidate.remove(0, 1);
  if (!looksLikeCallsign(candidate)) return false;
  setCall(candidate);
  return true;
}

void KeyboardOperator::setCall(const QString& call) {
  const auto value = call.trimmed().toUpper();
  if (value == call_) return;
  if (call_.isEmpty() && !value.isEmpty())
    qsoStartedMs_ = QDateTime::currentMSecsSinceEpoch();
  if (value.isEmpty()) qsoStartedMs_ = 0;
  call_ = value;
  emit qsoChanged();
}

void KeyboardOperator::setName(const QString& name) {
  if (name.trimmed() == name_) return;
  name_ = name.trimmed();
  emit qsoChanged();
}

void KeyboardOperator::setReportSent(const QString& report) {
  const auto value = report.trimmed().toUpper();
  if (value == reportSent_) return;
  reportSent_ = value;
  saveQsoFields();
  emit qsoChanged();
}

void KeyboardOperator::setReportReceived(const QString& report) {
  const auto value = report.trimmed().toUpper();
  if (value == reportReceived_) return;
  reportReceived_ = value;
  emit qsoChanged();
}

void KeyboardOperator::setExchange(const QString& exchange) {
  const auto value = exchange.trimmed().toUpper();
  if (value == exchange_) return;
  exchange_ = value;
  emit qsoChanged();
}

void KeyboardOperator::setSerial(const int serial) {
  const int value = std::clamp(serial, 1, 99'999);
  if (value == serial_) return;
  serial_ = value;
  saveQsoFields();
  emit serialChanged();
}

void KeyboardOperator::setMyName(const QString& name) {
  const auto value = name.trimmed().toUpper();
  if (value == myName_) return;
  myName_ = value;
  QSettings().setValue(QStringLiteral("keyboard/myName"), myName_);
  emit settingsChanged();
}

void KeyboardOperator::setCwSpeed(const int wpm) {
  const int value = std::clamp(wpm, 5, 60);
  if (value == cwSpeed_) return;
  cwSpeed_ = value;
  QSettings().setValue(QStringLiteral("keyboard/cwSpeed"), cwSpeed_);
  emit settingsChanged();
}

void KeyboardOperator::clearQso() {
  call_.clear();
  name_.clear();
  reportReceived_.clear();
  exchange_.clear();
  qsoStartedMs_ = 0;
  serialSent_ = false;
  emit qsoChanged();
}

void KeyboardOperator::completeQso() {
  setSerial(serial_ + 1);
  clearQso();
}

shdigi::MacroContext KeyboardOperator::context(const QString& myCall, const QString& myGrid) const {
  return {.myCall = myCall.toStdString(), .myGrid = myGrid.left(4).toStdString(),
          .myName = myName_.toStdString(), .call = call_.toStdString(),
          .name = name_.toStdString(), .reportSent = reportSent_.toStdString(),
          .reportReceived = reportReceived_.toStdString(),
          .exchangeReceived = exchange_.toStdString(), .serial = serial_};
}

void KeyboardOperator::saveQsoFields() const {
  QSettings settings;
  settings.setValue(QStringLiteral("keyboard/serial"), serial_);
  settings.setValue(QStringLiteral("keyboard/reportSent"), reportSent_);
}
