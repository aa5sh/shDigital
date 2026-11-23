// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

// A streaming text decoder (CW, RTTY). Every method runs on one worker thread.
class TextModeEngine {
 public:
  struct Text {
    QString text;
    double cost{-1.0};  // lower is better, 0..1; negative when unscored
  };
  struct Stats {
    double frequencyHz{0.0};  // CW pitch or RTTY centre
    double rate{0.0};         // CW speed in WPM
    double quality{0.0};      // 0..1 signal/decision quality
  };
  virtual ~TextModeEngine() = default;
  // Load models or allocate engines. Returns false with a reason on failure.
  virtual bool prepare(std::string& error) { static_cast<void>(error); return true; }
  // samples: 12 kHz mono receive audio.
  virtual void process(std::span<const float> samples, std::vector<Text>& out) = 0;
  // Forget audio and provisional text, e.g. after a stream discontinuity.
  virtual void reset() = 0;
  [[nodiscard]] virtual Stats stats() const = 0;
};

// One receiver's keyboard-mode decoder: lifecycle, a worker thread fed with
// receive audio, and the decoded transcript. Public methods run on the GUI
// thread; only the worker touches the engine.
class TextModeReceiver : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool active READ active NOTIFY activeChanged)
  Q_PROPERTY(QString status READ status NOTIFY statusChanged)
  Q_PROPERTY(bool canRetry READ canRetry NOTIFY statusChanged)
  Q_PROPERTY(QString transcript READ transcript NOTIFY transcriptChanged)

 public:
  ~TextModeReceiver() override;

  [[nodiscard]] bool active() const { return active_; }
  [[nodiscard]] QString status() const { return status_; }
  [[nodiscard]] bool canRetry() const { return canRetry_; }
  [[nodiscard]] QString transcript() const { return transcript_; }

  void setActive(bool active);
  // Feed 12 kHz mono receive audio. Ignored while inactive.
  void feed(const std::vector<float>& samples);
  // A stream discontinuity: drop queued audio and the decoder's state.
  void resetAudio();

  // Shows text we transmitted in the transcript (cost -2: drawn as TX).
  void appendTransmitted(const QString& text);
  Q_INVOKABLE void clearText();
  Q_INVOKABLE void retry();

 signals:
  void activeChanged();
  void statusChanged();
  void statsChanged();
  void transcriptChanged();
  // Newly decoded text. cost: lower is better, negative when unscored.
  void textDecoded(const QString& text, double cost);
  void textCleared();

 protected:
  // keepLineBreaks: RTTY prints its line feeds; CW folds breaks into spaces.
  TextModeReceiver(bool keepLineBreaks, QObject* parent);

  // GUI thread. begin() prepares (possibly asynchronously) and calls
  // launchWorker(); end() runs after the worker has stopped.
  virtual void begin() { launchWorker(false); }
  virtual void end() {}
  virtual std::unique_ptr<TextModeEngine> createEngine(QString& error) = 0;
  virtual void applyStats(const TextModeEngine::Stats& stats) = 0;

  void launchWorker(bool announceLoading);
  // Runs on the worker before its next block of audio. Dropped when idle, so
  // createEngine() must apply the receiver's current settings itself.
  void postToEngine(std::function<void(TextModeEngine&)> command);
  void setStatus(const QString& status, bool canRetry = false);
  // Stop and start again, keeping the active state.
  void restart();
  [[nodiscard]] bool workerRunning() const { return worker_.joinable(); }

 private:
  void start();
  void stop();
  void run(quint64 generation, bool announceLoading, std::unique_ptr<TextModeEngine> engine);
  void appendText(const QString& text, double cost);

  bool keepLineBreaks_;
  bool active_{false};
  QString status_;
  bool canRetry_{false};
  QString transcript_;

  // Worker hand-off. Guarded by mutex_.
  std::mutex mutex_;
  std::condition_variable wake_;
  std::vector<float> queue_;
  std::vector<std::function<void(TextModeEngine&)>> commands_;
  bool resetRequested_{false};
  std::atomic<bool> stopping_{false};
  std::atomic<quint64> generation_{0};
  std::thread worker_;
};
