// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "TextModeReceiver.hpp"
#include "shdigi/rtty/RttyDemodulator.hpp"

#include <QVariant>
#include <QVariantList>

// One receiver's RTTY decoder: centre/shift/baud/reverse/AFC settings,
// remembered per receiver, and click-to-tune with snapping to the signal.
class RttyReceiver final : public TextModeReceiver {
  Q_OBJECT
  Q_PROPERTY(double center READ center NOTIFY statsChanged)
  Q_PROPERTY(int shift READ shift WRITE setShift NOTIFY settingsChanged)
  Q_PROPERTY(double baud READ baud WRITE setBaud NOTIFY settingsChanged)
  Q_PROPERTY(bool reverse READ reverse WRITE setReverse NOTIFY settingsChanged)
  Q_PROPERTY(bool afc READ afc WRITE setAfc NOTIFY settingsChanged)
  Q_PROPERTY(double quality READ quality NOTIFY statsChanged)
  Q_PROPERTY(QVariantList shiftChoices READ shiftChoices CONSTANT)
  Q_PROPERTY(QVariantList baudChoices READ baudChoices CONSTANT)

 public:
  explicit RttyReceiver(QString settingsKey, QObject* parent = nullptr);
  ~RttyReceiver() override;

  [[nodiscard]] double center() const { return center_; }
  [[nodiscard]] int shift() const { return static_cast<int>(settings_.shiftHz); }
  [[nodiscard]] double baud() const { return settings_.baud; }
  [[nodiscard]] bool reverse() const { return settings_.reverse; }
  [[nodiscard]] bool afc() const { return settings_.afc; }
  [[nodiscard]] double quality() const { return quality_; }
  [[nodiscard]] QVariantList shiftChoices() const { return {QVariant(170), QVariant(200), QVariant(425), QVariant(850)}; }
  [[nodiscard]] QVariantList baudChoices() const { return {QVariant(45.45), QVariant(50.0), QVariant(75.0)}; }

  void setShift(int hz);
  void setBaud(double baud);
  void setReverse(bool reverse);
  void setAfc(bool afc);
  // Tune the centre to hz. snap: move to the strongest FSK pair within
  // 75 Hz of hz in the last second of audio.
  Q_INVOKABLE void tune(int hz, bool snap = true);

 signals:
  void settingsChanged();

 protected:
  void end() override;
  std::unique_ptr<TextModeEngine> createEngine(QString& error) override;
  void applyStats(const TextModeEngine::Stats& stats) override;

 private:
  // Sends the shape settings (shift, baud, sense, AFC) to the worker while
  // keeping the demodulator's own, AFC-adjusted, centre.
  void publishShape();
  void save() const;

  QString settingsKey_;
  shdigi::rtty::RttySettings settings_;
  double center_{1500.0};
  double quality_{0.0};
};
