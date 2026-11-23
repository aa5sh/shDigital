// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/cw/CwDecoderBackend.hpp"

#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class CwModelAssets;

// One receiver's CW decoder: backend selection, model preparation, and a
// worker thread that turns 12 kHz receive audio into text. Every public
// method runs on the GUI thread; only the worker touches the backend.
class CwReceiver final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString decoder READ decoder WRITE setDecoder NOTIFY decoderChanged)
  Q_PROPERTY(QStringList decoderKeys READ decoderKeys CONSTANT)
  Q_PROPERTY(QStringList decoderLabels READ decoderLabels CONSTANT)
  Q_PROPERTY(bool active READ active NOTIFY activeChanged)
  Q_PROPERTY(QString status READ status NOTIFY statusChanged)
  Q_PROPERTY(bool canRetry READ canRetry NOTIFY statusChanged)
  Q_PROPERTY(bool supportsTuning READ supportsTuning NOTIFY decoderChanged)
  Q_PROPERTY(double pitch READ pitch NOTIFY statsChanged)
  Q_PROPERTY(double speed READ speed NOTIFY statsChanged)
  Q_PROPERTY(bool pitchLocked READ pitchLocked WRITE setPitchLocked NOTIFY settingsChanged)
  Q_PROPERTY(bool speedLocked READ speedLocked WRITE setSpeedLocked NOTIFY settingsChanged)
  Q_PROPERTY(int pitchCenter READ pitchCenter NOTIFY settingsChanged)
  Q_PROPERTY(QString transcript READ transcript NOTIFY transcriptChanged)

 public:
  // settingsKey separates Main and Sub preferences, e.g. "main".
  explicit CwReceiver(QString settingsKey, QObject* parent = nullptr);
  ~CwReceiver() override;

  [[nodiscard]] QString decoder() const { return decoder_; }
  void setDecoder(const QString& key);
  [[nodiscard]] QStringList decoderKeys() const;
  [[nodiscard]] QStringList decoderLabels() const;
  [[nodiscard]] bool active() const { return active_; }
  [[nodiscard]] QString status() const { return status_; }
  [[nodiscard]] bool canRetry() const { return canRetry_; }
  [[nodiscard]] bool supportsTuning() const;
  [[nodiscard]] double pitch() const { return pitch_; }
  [[nodiscard]] double speed() const { return speed_; }
  [[nodiscard]] bool pitchLocked() const { return settings_.lockedPitchHz > 0; }
  [[nodiscard]] bool speedLocked() const { return settings_.lockedSpeedWpm > 0; }
  [[nodiscard]] int pitchCenter() const { return pitchCenter_; }
  [[nodiscard]] QString transcript() const { return transcript_; }

  void setActive(bool active);
  void setPitchLocked(bool locked);
  void setSpeedLocked(bool locked);
  // Feed 12 kHz mono receive audio. Ignored while inactive.
  void feed(const std::vector<float>& samples);
  // A stream discontinuity: drop queued audio and the decoder's state.
  void resetAudio();

  // Narrow the pitch search to +/-150 Hz around hz (ggmorse only); 0 = wide.
  Q_INVOKABLE void setPitchCenter(int hz);
  Q_INVOKABLE void clearText();
  Q_INVOKABLE void retry();

  static constexpr int kPitchHalfWidthHz = 150;

 signals:
  void decoderChanged();
  void activeChanged();
  void statusChanged();
  void statsChanged();
  void settingsChanged();
  void transcriptChanged();
  // Newly decoded text. cost: lower is better, negative when unscored.
  void textDecoded(const QString& text, double cost);
  void textCleared();

 private:
  void start();
  void stop();
  void launchWorker();
  void run(quint64 generation, bool needsModel, std::unique_ptr<shdigi::cw::ICwDecoderBackend> backend);
  void setStatus(const QString& status, bool canRetry = false);
  void publishSettings();
  void appendText(const QString& text, double cost);

  QString settingsKey_;
  QString decoder_;
  bool active_{false};
  QString status_;
  bool canRetry_{false};
  double pitch_{0};
  double speed_{0};
  int pitchCenter_{0};
  QString transcript_;
  shdigi::cw::CwDecodeSettings settings_;
  std::unique_ptr<CwModelAssets> assets_;

  // Worker hand-off. Guarded by mutex_.
  std::mutex mutex_;
  std::condition_variable wake_;
  std::vector<float> queue_;
  bool resetRequested_{false};
  bool settingsDirty_{false};
  shdigi::cw::CwDecodeSettings pendingSettings_;
  std::atomic<bool> stopping_{false};
  std::atomic<quint64> generation_{0};
  std::thread worker_;
};
