// SPDX-License-Identifier: GPL-3.0-or-later
#include "CwReceiver.hpp"

#include "CwModelAssets.hpp"

#include <QSettings>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <utility>

namespace {

// Up to eight seconds of audio may wait for a slow inference pass.
constexpr std::size_t kMaxQueuedSamples = shdigi::cw::kInputSampleRate * 8;
constexpr int kMaxTranscriptChars = 20'000;

const shdigi::cw::CwBackendInfo* backendInfo(const QString& key) {
  static const auto backends = shdigi::cw::availableBackends();
  for (const auto& backend : backends)
    if (QString::fromStdString(backend.key) == key) return &backend;
  return nullptr;
}

}  // namespace

CwReceiver::CwReceiver(QString settingsKey, QObject* parent)
    : QObject(parent), settingsKey_(std::move(settingsKey)) {
  QSettings settings;
  decoder_ = settings.value(QStringLiteral("cw/%1/decoder").arg(settingsKey_),
                            QStringLiteral("ggmorse")).toString();
  if (!backendInfo(decoder_)) decoder_ = QStringLiteral("ggmorse");
  setStatus(tr("Off"));
}

CwReceiver::~CwReceiver() {
  // Queued worker results die with this object; the join makes that safe.
  stop();
}

QStringList CwReceiver::decoderKeys() const {
  QStringList keys;
  for (const auto& backend : shdigi::cw::availableBackends())
    keys << QString::fromStdString(backend.key);
  return keys;
}

QStringList CwReceiver::decoderLabels() const {
  QStringList labels;
  for (const auto& backend : shdigi::cw::availableBackends())
    labels << QString::fromStdString(backend.label);
  return labels;
}

bool CwReceiver::supportsTuning() const { return decoder_ == QStringLiteral("ggmorse"); }

void CwReceiver::setDecoder(const QString& key) {
  if (key == decoder_ || !backendInfo(key)) return;
  const bool wasActive = active_;
  stop();
  decoder_ = key;
  QSettings().setValue(QStringLiteral("cw/%1/decoder").arg(settingsKey_), decoder_);
  pitch_ = speed_ = 0;
  emit decoderChanged();
  emit statsChanged();
  if (wasActive) start();
}

void CwReceiver::setActive(const bool active) {
  if (active == active_) return;
  if (active) start();
  else stop();
}

void CwReceiver::start() {
  if (active_) return;
  active_ = true;
  emit activeChanged();
  const auto* info = backendInfo(decoder_);
  if (!info || !info->needsModel) {
    launchWorker();
    return;
  }
  assets_ = std::make_unique<CwModelAssets>(CwModelAssets::directoryFor(decoder_),
                                            CwModelAssets::manifestFor(decoder_));
  connect(assets_.get(), &CwModelAssets::checking, this, [this] { setStatus(tr("Checking model…")); });
  connect(assets_.get(), &CwModelAssets::progress, this, [this](qint64 got, qint64 total) {
    setStatus(tr("Downloading model %1%").arg(total > 0 ? got * 100 / total : 0));
  });
  connect(assets_.get(), &CwModelAssets::failed, this, [this](const QString& reason) {
    setStatus(tr("Model unavailable: %1").arg(reason), true);
  });
  connect(assets_.get(), &CwModelAssets::ready, this, [this] {
    if (active_ && !worker_.joinable()) launchWorker();
  });
  assets_->ensure();
}

void CwReceiver::retry() {
  if (!active_) return;
  stop();
  start();
}

void CwReceiver::stop() {
  if (assets_) {
    assets_->disconnect(this);
    assets_->cancel();
    assets_.reset();
  }
  stopping_ = true;
  ++generation_;
  wake_.notify_all();
  if (worker_.joinable()) worker_.join();
  stopping_ = false;
  {
    std::lock_guard lock(mutex_);
    queue_.clear();
  }
  if (!active_) return;
  active_ = false;
  pitch_ = speed_ = 0;
  emit activeChanged();
  emit statsChanged();
  setStatus(tr("Off"));
}

void CwReceiver::launchWorker() {
  auto backend = shdigi::cw::createBackend(decoder_.toStdString(),
                                           CwModelAssets::directoryFor(decoder_).toStdString());
  if (!backend) {
    setStatus(tr("Decoder unavailable"), false);
    return;
  }
  setStatus(backendInfo(decoder_)->needsModel ? tr("Loading model…") : tr("Listening"));
  {
    std::lock_guard lock(mutex_);
    queue_.clear();
    resetRequested_ = false;
    pendingSettings_ = settings_;
    settingsDirty_ = true;
  }
  const quint64 generation = ++generation_;
  const bool needsModel = backendInfo(decoder_)->needsModel;
  worker_ = std::thread([this, generation, needsModel, b = std::move(backend)]() mutable {
    run(generation, needsModel, std::move(b));
  });
}

void CwReceiver::run(const quint64 generation, const bool needsModel,
                     std::unique_ptr<shdigi::cw::ICwDecoderBackend> backend) {
  const auto post = [this, generation](auto&& function) {
    QMetaObject::invokeMethod(this, [this, generation, f = std::forward<decltype(function)>(function)] {
      if (generation == generation_.load()) f();
    }, Qt::QueuedConnection);
  };
  std::string error;
  if (!backend->prepare(error)) {
    post([this, reason = QString::fromStdString(error)] { setStatus(reason, true); });
    return;
  }
  if (needsModel)
    post([this] { setStatus(tr("Listening")); });

  std::vector<float> samples;
  std::vector<shdigi::cw::CwTextChunk> chunks;
  float lastPitch = -1.0f, lastSpeed = -1.0f;
  while (!stopping_ && generation == generation_.load()) {
    bool reset = false;
    std::optional<shdigi::cw::CwDecodeSettings> settings;
    {
      std::unique_lock lock(mutex_);
      wake_.wait_for(lock, std::chrono::milliseconds(200), [this] {
        return stopping_ || !queue_.empty() || resetRequested_ || settingsDirty_;
      });
      samples.swap(queue_);
      queue_.clear();
      reset = std::exchange(resetRequested_, false);
      if (std::exchange(settingsDirty_, false)) settings = pendingSettings_;
    }
    if (stopping_) break;
    if (reset) {
      backend->reset();
      post([this] { appendText(QStringLiteral(" "), -1.0); });
    }
    if (settings) backend->applySettings(*settings);
    if (samples.empty()) continue;
    chunks.clear();
    backend->process(samples, chunks);
    samples.clear();
    for (auto& chunk : chunks) {
      // ggmorse emits Latin-1 (it decodes Æ, Ø and Å); the neural models ASCII.
      post([this, text = QString::fromLatin1(chunk.text.data(), static_cast<qsizetype>(chunk.text.size())),
            cost = static_cast<double>(chunk.cost)] { appendText(text, cost); });
    }
    const float pitch = backend->estimatedPitchHz();
    const float speed = backend->estimatedSpeedWpm();
    if (std::abs(pitch - lastPitch) >= 1.0f || std::abs(speed - lastSpeed) >= 0.5f) {
      lastPitch = pitch;
      lastSpeed = speed;
      post([this, pitch, speed] {
        pitch_ = pitch;
        speed_ = speed;
        emit statsChanged();
      });
    }
  }
}

void CwReceiver::feed(const std::vector<float>& samples) {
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

void CwReceiver::resetAudio() {
  {
    std::lock_guard lock(mutex_);
    queue_.clear();
    resetRequested_ = true;
  }
  wake_.notify_one();
}

void CwReceiver::publishSettings() {
  {
    std::lock_guard lock(mutex_);
    pendingSettings_ = settings_;
    settingsDirty_ = true;
  }
  wake_.notify_one();
  emit settingsChanged();
}

void CwReceiver::setPitchLocked(const bool locked) {
  if (locked == pitchLocked()) return;
  if (locked && pitch_ <= 0) { emit settingsChanged(); return; }
  settings_.lockedPitchHz = locked ? static_cast<float>(pitch_) : -1.0f;
  publishSettings();
}

void CwReceiver::setSpeedLocked(const bool locked) {
  if (locked == speedLocked()) return;
  if (locked && speed_ <= 0) { emit settingsChanged(); return; }
  settings_.lockedSpeedWpm = locked ? static_cast<float>(speed_) : -1.0f;
  publishSettings();
}

void CwReceiver::setPitchCenter(const int hz) {
  pitchCenter_ = hz > 0 ? std::clamp(hz, 100 + kPitchHalfWidthHz, 3000 - kPitchHalfWidthHz) : 0;
  settings_.pitchMinHz = pitchCenter_ ? pitchCenter_ - kPitchHalfWidthHz : 200;
  settings_.pitchMaxHz = pitchCenter_ ? pitchCenter_ + kPitchHalfWidthHz : 1200;
  // A new tone search replaces a lock on the old tone.
  settings_.lockedPitchHz = -1.0f;
  publishSettings();
}

void CwReceiver::clearText() {
  transcript_.clear();
  emit transcriptChanged();
  emit textCleared();
}

void CwReceiver::appendText(const QString& text, const double cost) {
  if (text.isEmpty()) return;
  // Collapse decoder line breaks and repeated separators into single spaces.
  QString clean = text;
  clean.replace(QLatin1Char('\n'), QLatin1Char(' ')).replace(QLatin1Char('\r'), QLatin1Char(' '));
  if (clean.trimmed().isEmpty()) {
    if (transcript_.isEmpty() || transcript_.endsWith(QLatin1Char(' '))) return;
    clean = QStringLiteral(" ");
  } else if (transcript_.endsWith(QLatin1Char(' ')) && clean.startsWith(QLatin1Char(' '))) {
    while (clean.startsWith(QLatin1Char(' '))) clean.remove(0, 1);
  }
  transcript_ += clean;
  if (transcript_.size() > kMaxTranscriptChars)
    transcript_.remove(0, transcript_.size() - kMaxTranscriptChars);
  emit transcriptChanged();
  emit textDecoded(clean, cost);
}

void CwReceiver::setStatus(const QString& status, const bool canRetry) {
  if (status == status_ && canRetry == canRetry_) return;
  status_ = status;
  canRetry_ = canRetry;
  emit statusChanged();
}
