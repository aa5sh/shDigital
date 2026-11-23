// SPDX-License-Identifier: GPL-3.0-or-later
// ggmorse (MIT, Georgi Gerganov) receive backend. The frame-at-a-time feeding
// and parameter handling follow AetherSDR's CwDecoder (GPL-3.0-or-later).
#include "GgmorseBackend.hpp"

#include "ggmorse/ggmorse.h"

#include <cmath>
#include <cstring>

namespace shdigi::cw {

GgmorseBackend::GgmorseBackend() = default;
GgmorseBackend::~GgmorseBackend() = default;

int GgmorseBackend::frameSamples() {
  return GGMorse::kDefaultSamplesPerFrame *
         static_cast<int>(kInputSampleRate / GGMorse::kBaseSampleRate);
}

bool GgmorseBackend::prepare(std::string&) {
  reset();
  return true;
}

void GgmorseBackend::createEngine() {
  GGMorse::Parameters params{};
  params.sampleRateInp = static_cast<float>(kInputSampleRate);
  params.sampleRateOut = static_cast<float>(kInputSampleRate);
  params.samplesPerFrame = GGMorse::kDefaultSamplesPerFrame;
  params.sampleFormatInp = GGMORSE_SAMPLE_FORMAT_F32;
  params.sampleFormatOut = GGMORSE_SAMPLE_FORMAT_F32;
  engine_ = std::make_unique<GGMorse>(params);
  settingsDirty_ = true;
}

void GgmorseBackend::reset() {
  engine_.reset();
  pending_.clear();
  pitch_ = 0.0f;
  speed_ = 0.0f;
}

void GgmorseBackend::applySettings(const CwDecodeSettings& settings) {
  settings_ = settings;
  settingsDirty_ = true;
}

void GgmorseBackend::process(const std::span<const float> samples,
                             std::vector<CwTextChunk>& out) {
  for (const float sample : samples) {
    if (!std::isfinite(sample)) { reset(); return; }
  }
  pending_.insert(pending_.end(), samples.begin(), samples.end());
  std::size_t offset = 0;
  for (;;) {
    if (!engine_) createEngine();
    if (settingsDirty_) {
      auto decode = GGMorse::getDefaultParametersDecode();
      decode.frequency_hz = settings_.lockedPitchHz > 0 ? settings_.lockedPitchHz : -1.0f;
      decode.speed_wpm = settings_.lockedSpeedWpm > 0 ? settings_.lockedSpeedWpm : -1.0f;
      decode.frequencyRangeMin_hz = static_cast<float>(settings_.pitchMinHz);
      decode.frequencyRangeMax_hz = static_cast<float>(settings_.pitchMaxHz);
      decode.speedRangeMin_wpm = static_cast<float>(settings_.speedMinWpm);
      decode.speedRangeMax_wpm = static_cast<float>(settings_.speedMaxWpm);
      engine_->setParametersDecode(decode);
      settingsDirty_ = false;
    }
    bool supplied = false;
    engine_->decode([&](void* data, const std::uint32_t maxBytes) -> std::uint32_t {
      // ggmorse rejects partial reads; supply one exact request per decode().
      const std::size_t wanted = maxBytes / sizeof(float);
      if (supplied || wanted == 0 || maxBytes % sizeof(float) != 0 ||
          pending_.size() - offset < wanted) return 0;
      std::memcpy(data, pending_.data() + offset, maxBytes);
      offset += wanted;
      supplied = true;
      return maxBytes;
    });
    if (!supplied) break;
    const auto& stats = engine_->getStatistics();
    GGMorse::TxRx rx;
    if (engine_->takeRxData(rx) > 0 && stats.costFunction < 1.0f) {
      out.push_back({std::string(reinterpret_cast<const char*>(rx.data()), rx.size()),
                     stats.costFunction});
    }
    if (stats.estimatedPitch_Hz > 0) {
      pitch_ = settings_.lockedPitchHz > 0 ? settings_.lockedPitchHz : stats.estimatedPitch_Hz;
      speed_ = settings_.lockedSpeedWpm > 0 ? settings_.lockedSpeedWpm : stats.estimatedSpeed_wpm;
    }
  }
  pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(offset));
}

}  // namespace shdigi::cw
