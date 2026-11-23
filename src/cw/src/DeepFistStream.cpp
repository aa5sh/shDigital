// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted for shDigital from AetherSDR src/core/deepfist/DeepFistStream.cpp
// (GPL-3.0-or-later).
#include "DeepFistStream.hpp"

#include "DeepFistCtc.h"
#include "DeepFistModel.h"

#include <algorithm>
#include <cmath>

namespace shdigi::cw {

bool DeepFistStream::Parameters::valid() const {
  return tickSamples >= 320 && tickSamples <= 3200 && std::isfinite(guardSeconds) &&
         guardSeconds >= 0.4 && guardSeconds <= 3.0 && std::isfinite(slowGuardSeconds) &&
         slowGuardSeconds >= guardSeconds && slowGuardSeconds <= 3.0 && slowBelowWpm >= 0 &&
         slowBelowWpm <= 30 && std::isfinite(activityThreshold) && activityThreshold >= 1.f &&
         activityThreshold <= 100.f && (!normalizeActivity || requireCompletedMark);
}

DeepFistStream::Parameters DeepFistStream::appParameters() {
  Parameters parameters;
  parameters.requireCompletedMark = true;
  parameters.carryPending = true;
  parameters.normalizeActivity = true;
  // The stream default (12) gates out weak off-air CW (AetherSDR #5950);
  // steady carriers are held off by the completed-mark guard instead.
  parameters.activityThreshold = 3.f;
  return parameters;
}

DeepFistStream::DeepFistStream(const Parameters& parameters)
    : parameters_(parameters), failed_(!parameters.valid()) {}

bool DeepFistStream::hasCompletedMark(const float* samples, const int count) {
  // A rising edge alone is also a receiver/carrier startup. Require an observed
  // key-up after a plausible mark. 5 ms energy bins suppress carrier ripple.
  if (!samples || count <= 0 || count > kWindow) return false;
  constexpr int kBinSamples = 16;
  std::vector<float> power;
  power.reserve(static_cast<std::size_t>(count / kBinSamples));
  float peak = 0.f;
  for (int i = 0; i + kBinSamples <= count; i += kBinSamples) {
    float sum = 0.f;
    for (int j = 0; j < kBinSamples; ++j) sum += samples[i + j] * samples[i + j];
    power.push_back(sum);
    peak = std::max(peak, sum);
  }
  if (peak <= 1e-12f) return false;
  int run = 0;
  for (const float value : power) {
    if (value > peak * 0.25f) {
      ++run;
    } else {
      if (run >= 2 && run <= 180) return true;
      run = 0;
    }
  }
  return false;
}

float DeepFistStream::spanConfidence(const float* logProbs, const int frames, const int classes,
                                     const int frame, const int id) {
  if (!logProbs || frames <= 0 || classes <= 0 || frame < 0 || frame >= frames || id < 0 ||
      id >= classes)
    return 0.f;
  double sum = 0;
  int count = 0;
  for (int t = frame; t < frames; ++t) {
    const float* row = logProbs + static_cast<std::size_t>(t) * classes;
    const float* best = std::max_element(row, row + classes);
    if (t > frame && best - row != id) break;
    double total = 0;
    for (int c = 0; c < classes; ++c) total += std::exp(double(row[c]) - *best);
    sum += std::exp(double(row[id]) - *best) / total;
    ++count;
  }
  return static_cast<float>(sum / count);
}

std::string DeepFistStream::process(const float* samples, const int count,
                                    lyra::dsp::DeepFistModel& model,
                                    std::vector<DeepFistCommitter::Piece>* pieces) {
  if (failed_) return {};
  std::string result;
  for (int i = 0; i < count; ++i) {
    ring_[samples_ % kWindow] = samples[i];
    ++samples_;
    if (samples_ % static_cast<std::uint64_t>(parameters_.tickSamples) != 0 || samples_ < 3200)
      continue;
    const int start = static_cast<int>(samples_ % kWindow);
    std::copy(ring_.begin() + start, ring_.end(), window_.begin());
    std::copy(ring_.begin(), ring_.begin() + start, window_.end() - start);
    const double end = static_cast<double>(samples_) / 3200.0;
    // Slow characters need more right context.
    const int wpm = model.keyingWpm(window_.data(), kWindow);
    lastWpm_ = wpm;
    const double settled = end - ((wpm > 0 && wpm < parameters_.slowBelowWpm)
                                      ? parameters_.slowGuardSeconds
                                      : parameters_.guardSeconds);
    // Normalize only the gate measurement; inference audio stays unchanged.
    std::vector<float> activity;
    if (parameters_.normalizeActivity) {
      activity = window_;
      float peak = 0.f;
      for (const float value : activity) peak = std::max(peak, std::abs(value));
      if (peak > 1e-9f && std::isfinite(peak))
        for (float& value : activity) value = (value / peak) * 0.2f;
    }
    const float ratio = model.keyingRatio(
        parameters_.normalizeActivity ? activity.data() : window_.data(), kWindow);
    const bool completedMark =
        !parameters_.requireCompletedMark || hasCompletedMark(window_.data(), kWindow);
    const bool gated = ratio < parameters_.activityThreshold ||
                       (parameters_.requireCompletedMark && !completedMark);
    std::vector<DeepFistCommitter::Token> tokens;
    if (!gated) {
      int frames = 0, classes = 0;
      if (!model.infer(window_.data(), kWindow, logits_, frames, classes) || frames <= 0 ||
          classes != 48) {
        failed_ = true;
        return {};
      }
      const lyra::dsp::CtcFrames decoded =
          lyra::dsp::greedyCtcFrames(logits_.data(), frames, classes);
      const std::size_t tokenCount = model.tokens().size();
      for (std::size_t j = 0; j < decoded.ids.size(); ++j) {
        if (decoded.ids[j] < 0 || static_cast<std::size_t>(decoded.ids[j]) >= tokenCount)
          continue;
        const double time = end - 6.0 + decoded.frames[j] * 6.0 / frames;
        tokens.push_back({decoded.ids[j], time,
                          model.tokens()[static_cast<std::size_t>(decoded.ids[j])],
                          spanConfidence(logits_.data(), frames, classes, decoded.frames[j],
                                         decoded.ids[j])});
      }
    }
    result += committer_.process(tokens, gated, end, settled, parameters_.carryPending, pieces);
  }
  return result;
}

}  // namespace shdigi::cw
