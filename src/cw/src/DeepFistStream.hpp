// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted for shDigital from AetherSDR src/core/deepfist/DeepFistStream
// (GPL-3.0-or-later). The developer observation traces are omitted and QString
// is replaced by std::string; the published-text path is unchanged.
#pragma once

#include "DeepFistCommitter.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace lyra::dsp { class DeepFistModel; }

namespace shdigi::cw {

// One worker owns this fixed-memory 3.2 kHz streaming context.
class DeepFistStream {
 public:
  struct Parameters {
    int tickSamples = 1280;
    double guardSeconds = 1.3;
    double slowGuardSeconds = 2.2;
    int slowBelowWpm = 13;
    float activityThreshold = 12.f;
    bool requireCompletedMark = false;
    bool carryPending = false;
    bool normalizeActivity = false;
    bool valid() const;
  };
  // The parameters AetherSDR runs DeepFist with in the application.
  static Parameters appParameters();

  DeepFistStream() = default;
  explicit DeepFistStream(const Parameters& parameters);

  std::string process(const float* samples, int count, lyra::dsp::DeepFistModel& model,
                      std::vector<DeepFistCommitter::Piece>* pieces = nullptr);
  static float spanConfidence(const float* logProbs, int frames, int classes, int frame, int id);
  static bool hasCompletedMark(const float* samples, int count);
  bool failed() const { return failed_; }
  // Estimated keying speed of the latest analysed window, 0 if unknown.
  int lastWpm() const { return lastWpm_; }

 private:
  static constexpr int kWindow = 19200;
  Parameters parameters_;
  std::vector<float> ring_ = std::vector<float>(kWindow, 0.f);
  std::vector<float> window_ = std::vector<float>(kWindow, 0.f);
  std::vector<float> logits_;
  std::uint64_t samples_ = 0;
  DeepFistCommitter committer_;
  bool failed_ = false;
  int lastWpm_ = 0;
};

}  // namespace shdigi::cw
