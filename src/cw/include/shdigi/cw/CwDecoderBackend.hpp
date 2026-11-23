// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace shdigi::cw {

// Receive audio reaches every CW backend as 12 kHz mono float PCM, the same
// stream the FT8/FT4 pipeline uses.
inline constexpr int kInputSampleRate = 12'000;

// A run of decoded text. cost follows the ggmorse convention: lower is better,
// roughly 0..1. A negative cost means the backend has no confidence for it.
struct CwTextChunk {
  std::string text;
  float cost{-1.0f};
};

struct CwDecodeSettings {
  int pitchMinHz{200};
  int pitchMaxHz{1200};
  int speedMinWpm{-1};  // -1 keeps the backend default search range
  int speedMaxWpm{-1};
  float lockedPitchHz{-1.0f};  // > 0 fixes the tone; otherwise auto-detect
  float lockedSpeedWpm{-1.0f};  // > 0 fixes the speed; otherwise auto-detect
};

// Every method runs on one decode worker thread. Backends are not thread-safe.
class ICwDecoderBackend {
 public:
  virtual ~ICwDecoderBackend() = default;
  // Load models or allocate engines. Returns false with a reason on failure.
  virtual bool prepare(std::string& error) = 0;
  virtual void process(std::span<const float> samples12k,
                       std::vector<CwTextChunk>& out) = 0;
  // Forget all audio and provisional text, e.g. after a stream discontinuity.
  virtual void reset() = 0;
  virtual void applySettings(const CwDecodeSettings&) {}
  // Whether pitch/speed ranges and locks affect this backend.
  [[nodiscard]] virtual bool supportsTuning() const { return false; }
  [[nodiscard]] virtual float estimatedPitchHz() const { return 0.0f; }
  [[nodiscard]] virtual float estimatedSpeedWpm() const { return 0.0f; }
};

struct CwBackendInfo {
  std::string key;          // stable settings key: "ggmorse", "deepfist", "deepcw"
  std::string label;        // operator-facing name
  bool needsModel{false};   // model files must be present in modelDirectory
};

// Backends compiled into this build, ggmorse first.
[[nodiscard]] std::vector<CwBackendInfo> availableBackends();
// modelDirectory holds the downloaded model files for neural backends.
[[nodiscard]] std::unique_ptr<ICwDecoderBackend> createBackend(
    std::string_view key, const std::string& modelDirectory);

}  // namespace shdigi::cw
