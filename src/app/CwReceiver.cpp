// SPDX-License-Identifier: GPL-3.0-or-later
#include "CwReceiver.hpp"

#include "CwModelAssets.hpp"

#include <QSettings>

#include <algorithm>

namespace {

const shdigi::cw::CwBackendInfo* backendInfo(const QString& key) {
  static const auto backends = shdigi::cw::availableBackends();
  for (const auto& backend : backends)
    if (QString::fromStdString(backend.key) == key) return &backend;
  return nullptr;
}

// Adapts a CW backend to the shared text-mode worker.
class CwEngine final : public TextModeEngine {
 public:
  explicit CwEngine(std::unique_ptr<shdigi::cw::ICwDecoderBackend> backend)
      : backend_(std::move(backend)) {}

  bool prepare(std::string& error) override { return backend_->prepare(error); }

  void process(std::span<const float> samples, std::vector<Text>& out) override {
    chunks_.clear();
    backend_->process(samples, chunks_);
    for (const auto& chunk : chunks_) {
      // ggmorse emits Latin-1 (it decodes Æ, Ø and Å); the neural models ASCII.
      out.push_back({QString::fromLatin1(chunk.text.data(), static_cast<qsizetype>(chunk.text.size())),
                     static_cast<double>(chunk.cost)});
    }
  }

  void reset() override { backend_->reset(); }

  [[nodiscard]] Stats stats() const override {
    return {backend_->estimatedPitchHz(), backend_->estimatedSpeedWpm(), 0.0};
  }

  shdigi::cw::ICwDecoderBackend& backend() { return *backend_; }

 private:
  std::unique_ptr<shdigi::cw::ICwDecoderBackend> backend_;
  std::vector<shdigi::cw::CwTextChunk> chunks_;
};

}  // namespace

CwReceiver::CwReceiver(QString settingsKey, QObject* parent)
    : TextModeReceiver(false, parent), settingsKey_(std::move(settingsKey)) {
  decoder_ = QSettings().value(QStringLiteral("cw/%1/decoder").arg(settingsKey_),
                               QStringLiteral("ggmorse")).toString();
  if (!backendInfo(decoder_)) decoder_ = QStringLiteral("ggmorse");
}

CwReceiver::~CwReceiver() { setActive(false); }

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
  const bool wasActive = active();
  setActive(false);
  decoder_ = key;
  QSettings().setValue(QStringLiteral("cw/%1/decoder").arg(settingsKey_), decoder_);
  pitch_ = speed_ = 0;
  emit decoderChanged();
  emit statsChanged();
  if (wasActive) setActive(true);
}

void CwReceiver::begin() {
  const auto* info = backendInfo(decoder_);
  if (!info || !info->needsModel) {
    launchWorker(false);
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
  connect(assets_.get(), &CwModelAssets::ready, this, [this] { launchWorker(true); });
  assets_->ensure();
}

void CwReceiver::end() {
  if (assets_) {
    assets_->disconnect(this);
    assets_->cancel();
    assets_.reset();
  }
  pitch_ = speed_ = 0;
  emit statsChanged();
}

std::unique_ptr<TextModeEngine> CwReceiver::createEngine(QString& error) {
  auto backend = shdigi::cw::createBackend(decoder_.toStdString(),
                                           CwModelAssets::directoryFor(decoder_).toStdString());
  if (!backend) {
    error = tr("Decoder unavailable");
    return nullptr;
  }
  backend->applySettings(settings_);
  return std::make_unique<CwEngine>(std::move(backend));
}

void CwReceiver::applyStats(const TextModeEngine::Stats& stats) {
  pitch_ = stats.frequencyHz;
  speed_ = stats.rate;
}

void CwReceiver::publishSettings() {
  postToEngine([settings = settings_](TextModeEngine& engine) {
    static_cast<CwEngine&>(engine).backend().applySettings(settings);
  });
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
