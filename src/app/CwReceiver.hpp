// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "TextModeReceiver.hpp"
#include "shdigi/cw/CwDecoderBackend.hpp"

#include <QStringList>

#include <memory>

class CwModelAssets;

// One receiver's CW decoder: backend selection (ggmorse, DeepFist, DeepCW),
// model download for the neural backends, and pitch/speed control.
class CwReceiver final : public TextModeReceiver {
  Q_OBJECT
  Q_PROPERTY(QString decoder READ decoder WRITE setDecoder NOTIFY decoderChanged)
  Q_PROPERTY(QStringList decoderKeys READ decoderKeys CONSTANT)
  Q_PROPERTY(QStringList decoderLabels READ decoderLabels CONSTANT)
  Q_PROPERTY(bool supportsTuning READ supportsTuning NOTIFY decoderChanged)
  Q_PROPERTY(double pitch READ pitch NOTIFY statsChanged)
  Q_PROPERTY(double speed READ speed NOTIFY statsChanged)
  Q_PROPERTY(bool pitchLocked READ pitchLocked WRITE setPitchLocked NOTIFY settingsChanged)
  Q_PROPERTY(bool speedLocked READ speedLocked WRITE setSpeedLocked NOTIFY settingsChanged)
  Q_PROPERTY(int pitchCenter READ pitchCenter NOTIFY settingsChanged)

 public:
  // settingsKey separates Main and Sub preferences, e.g. "main".
  explicit CwReceiver(QString settingsKey, QObject* parent = nullptr);
  ~CwReceiver() override;

  [[nodiscard]] QString decoder() const { return decoder_; }
  void setDecoder(const QString& key);
  [[nodiscard]] QStringList decoderKeys() const;
  [[nodiscard]] QStringList decoderLabels() const;
  [[nodiscard]] bool supportsTuning() const;
  [[nodiscard]] double pitch() const { return pitch_; }
  [[nodiscard]] double speed() const { return speed_; }
  [[nodiscard]] bool pitchLocked() const { return settings_.lockedPitchHz > 0; }
  [[nodiscard]] bool speedLocked() const { return settings_.lockedSpeedWpm > 0; }
  [[nodiscard]] int pitchCenter() const { return pitchCenter_; }

  void setPitchLocked(bool locked);
  void setSpeedLocked(bool locked);
  // Narrow the pitch search to +/-150 Hz around hz (ggmorse only); 0 = wide.
  Q_INVOKABLE void setPitchCenter(int hz);

  static constexpr int kPitchHalfWidthHz = 150;

 signals:
  void decoderChanged();
  void settingsChanged();

 protected:
  void begin() override;
  void end() override;
  std::unique_ptr<TextModeEngine> createEngine(QString& error) override;
  void applyStats(const TextModeEngine::Stats& stats) override;

 private:
  void publishSettings();

  QString settingsKey_;
  QString decoder_;
  double pitch_{0};
  double speed_{0};
  int pitchCenter_{0};
  shdigi::cw::CwDecodeSettings settings_;
  std::unique_ptr<CwModelAssets> assets_;
};
