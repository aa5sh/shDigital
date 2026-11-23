// SPDX-License-Identifier: GPL-3.0-or-later
#include "TextModeReceiver.hpp"

#include <chrono>
#include <cmath>
#include <utility>

namespace {

// Up to eight seconds of 12 kHz audio may wait for a slow inference pass.
constexpr std::size_t kMaxQueuedSamples = 12'000 * 8;
constexpr int kMaxTranscriptChars = 20'000;

}  // namespace

TextModeReceiver::TextModeReceiver(const bool keepLineBreaks, QObject* parent)
    : QObject(parent), keepLineBreaks_(keepLineBreaks) {
  setStatus(tr("Off"));
}

TextModeReceiver::~TextModeReceiver() {
  // Subclasses stop first (their end() must not run here); this join is the
  // backstop. Queued worker results die with this object.
  stopping_ = true;
  ++generation_;
  wake_.notify_all();
  if (worker_.joinable()) worker_.join();
}

void TextModeReceiver::setActive(const bool active) {
  if (active == active_) return;
  if (active) start();
  else stop();
}

void TextModeReceiver::start() {
  if (active_) return;
  active_ = true;
  emit activeChanged();
  begin();
}

void TextModeReceiver::stop() {
  stopping_ = true;
  ++generation_;
  wake_.notify_all();
  if (worker_.joinable()) worker_.join();
  stopping_ = false;
  {
    std::lock_guard lock(mutex_);
    queue_.clear();
    commands_.clear();
  }
  if (!active_) return;
  active_ = false;
  end();
  emit activeChanged();
  setStatus(tr("Off"));
}

void TextModeReceiver::restart() {
  if (!active_) return;
  stop();
  start();
}

void TextModeReceiver::retry() { restart(); }

void TextModeReceiver::launchWorker(const bool announceLoading) {
  if (!active_ || worker_.joinable()) return;
  QString error;
  auto engine = createEngine(error);
  if (!engine) {
    setStatus(error.isEmpty() ? tr("Decoder unavailable") : error, false);
    return;
  }
  setStatus(announceLoading ? tr("Loading model…") : tr("Listening"));
  {
    std::lock_guard lock(mutex_);
    queue_.clear();
    commands_.clear();
    resetRequested_ = false;
  }
  const quint64 generation = ++generation_;
  worker_ = std::thread([this, generation, announceLoading, e = std::move(engine)]() mutable {
    run(generation, announceLoading, std::move(e));
  });
}

void TextModeReceiver::run(const quint64 generation, const bool announceLoading,
                           std::unique_ptr<TextModeEngine> engine) {
  const auto post = [this, generation](auto&& function) {
    QMetaObject::invokeMethod(this, [this, generation, f = std::forward<decltype(function)>(function)] {
      if (generation == generation_.load()) f();
    }, Qt::QueuedConnection);
  };
  std::string error;
  if (!engine->prepare(error)) {
    post([this, reason = QString::fromStdString(error)] { setStatus(reason, true); });
    return;
  }
  if (announceLoading) post([this] { setStatus(tr("Listening")); });

  std::vector<float> samples;
  std::vector<std::function<void(TextModeEngine&)>> commands;
  std::vector<TextModeEngine::Text> texts;
  TextModeEngine::Stats last{-1.0, -1.0, -1.0};
  while (!stopping_ && generation == generation_.load()) {
    bool reset = false;
    {
      std::unique_lock lock(mutex_);
      wake_.wait_for(lock, std::chrono::milliseconds(200), [this] {
        return stopping_ || !queue_.empty() || resetRequested_ || !commands_.empty();
      });
      samples.swap(queue_);
      queue_.clear();
      commands.swap(commands_);
      commands_.clear();
      reset = std::exchange(resetRequested_, false);
    }
    if (stopping_) break;
    if (reset) {
      engine->reset();
      post([this] { appendText(QStringLiteral(" "), -1.0); });
    }
    for (auto& command : commands) command(*engine);
    commands.clear();
    if (!samples.empty()) {
      texts.clear();
      engine->process(samples, texts);
      samples.clear();
      for (auto& text : texts)
        post([this, t = std::move(text)] { appendText(t.text, t.cost); });
    }
    const auto stats = engine->stats();
    if (std::abs(stats.frequencyHz - last.frequencyHz) >= 0.5 ||
        std::abs(stats.rate - last.rate) >= 0.5 || std::abs(stats.quality - last.quality) >= 0.02) {
      last = stats;
      post([this, stats] {
        applyStats(stats);
        emit statsChanged();
      });
    }
  }
}

void TextModeReceiver::postToEngine(std::function<void(TextModeEngine&)> command) {
  if (!worker_.joinable()) return;
  {
    std::lock_guard lock(mutex_);
    commands_.push_back(std::move(command));
  }
  wake_.notify_one();
}

void TextModeReceiver::feed(const std::vector<float>& samples) {
  if (!active_ || !worker_.joinable() || samples.empty()) return;
  {
    std::lock_guard lock(mutex_);
    if (queue_.size() + samples.size() > kMaxQueuedSamples) {
      // The decoder fell behind; start again on fresh audio.
      queue_.clear();
      resetRequested_ = true;
    }
    queue_.insert(queue_.end(), samples.begin(), samples.end());
  }
  wake_.notify_one();
}

void TextModeReceiver::resetAudio() {
  {
    std::lock_guard lock(mutex_);
    queue_.clear();
    resetRequested_ = true;
  }
  wake_.notify_one();
}

void TextModeReceiver::appendTransmitted(const QString& text) {
  if (text.trimmed().isEmpty()) return;
  // On its own words: separate from any partly received text.
  if (!transcript_.isEmpty() && !transcript_.endsWith(QLatin1Char(' ')) &&
      !transcript_.endsWith(QLatin1Char('\n')))
    appendText(QStringLiteral(" "), -1.0);
  appendText(text.trimmed() + QLatin1Char(' '), -2.0);
}

void TextModeReceiver::clearText() {
  transcript_.clear();
  emit transcriptChanged();
  emit textCleared();
}

void TextModeReceiver::appendText(const QString& text, const double cost) {
  if (text.isEmpty()) return;
  QString clean = text;
  clean.remove(QLatin1Char('\r'));
  if (!keepLineBreaks_) clean.replace(QLatin1Char('\n'), QLatin1Char(' '));
  const bool blank = clean.trimmed().isEmpty() && !clean.contains(QLatin1Char('\n'));
  if (blank) {
    // Separators never stack: one space, and none at the start.
    if (transcript_.isEmpty() || transcript_.endsWith(QLatin1Char(' ')) ||
        transcript_.endsWith(QLatin1Char('\n'))) return;
    clean = QStringLiteral(" ");
  } else if (!keepLineBreaks_ && transcript_.endsWith(QLatin1Char(' '))) {
    while (clean.startsWith(QLatin1Char(' '))) clean.remove(0, 1);
  }
  if (clean.isEmpty()) return;
  if (keepLineBreaks_ && clean == QStringLiteral("\n") && transcript_.endsWith(QStringLiteral("\n\n")))
    return;  // at most one blank line
  transcript_ += clean;
  if (transcript_.size() > kMaxTranscriptChars)
    transcript_.remove(0, transcript_.size() - kMaxTranscriptChars);
  emit transcriptChanged();
  emit textDecoded(clean, cost);
}

void TextModeReceiver::setStatus(const QString& status, const bool canRetry) {
  if (status == status_ && canRetry == canRetry_) return;
  status_ = status;
  canRetry_ = canRetry;
  emit statusChanged();
}
