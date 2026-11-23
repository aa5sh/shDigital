// SPDX-License-Identifier: GPL-3.0-or-later
// DeepCW and DeepFist receive backends. Both models run at 3.2 kHz, so the
// 12 kHz receive stream is resampled by 4/15 with an anti-alias filter whose
// passband covers the models' CW bands (DeepCW analyses 400-1200 Hz).
#include "NeuralBackends.hpp"

#include "DeepCwCommitter.hpp"
#include "DeepCwEngine.hpp"
#include "DeepFistModel.h"
#include "DeepFistStream.hpp"
#include "shdigi/cw/RationalResampler.hpp"

#include <cmath>

namespace shdigi::cw {
namespace {

RationalResampler makeResampler() {
  // 12 kHz * 4 / 15 = 3.2 kHz. Pass 0-1250 Hz; aliases from 1950 Hz and up
  // would fold into 1250-1600 Hz, outside both models' analysis bands.
  return RationalResampler(4, 15, kInputSampleRate, 1600.0, 700.0, 80.0);
}

bool finite(std::span<const float> samples) {
  for (const float sample : samples)
    if (!std::isfinite(sample)) return false;
  return true;
}

class DeepCwBackend final : public ICwDecoderBackend {
 public:
  explicit DeepCwBackend(std::string directory) : directory_(std::move(directory)) {}

  bool prepare(std::string& error) override {
    if (!engine_.loadModel(directory_ + "/model.onnx")) {
      error = "DeepCW model failed to load";
      return false;
    }
    return true;
  }

  void process(std::span<const float> samples, std::vector<CwTextChunk>& out) override {
    if (!finite(samples)) { reset(); return; }
    scratch_.clear();
    resampler_.process(samples, scratch_);
    if (scratch_.empty()) return;
    const auto result = committer_.push(scratch_.data(), scratch_.size(), engine_);
    if (result.decoded && result.pitchHz > 0) pitch_ = result.pitchHz;
    if (!result.text.empty()) out.push_back({result.text, 1.0f - result.meanConf});
  }

  void reset() override {
    resampler_.reset();
    committer_.reset();
    pitch_ = 0.0f;
  }

  [[nodiscard]] float estimatedPitchHz() const override { return pitch_; }

 private:
  std::string directory_;
  DeepCwEngine engine_;
  DeepCwCommitter committer_{5.0};
  RationalResampler resampler_ = makeResampler();
  std::vector<float> scratch_;
  float pitch_{0.0f};
};

class DeepFistBackend final : public ICwDecoderBackend {
 public:
  explicit DeepFistBackend(std::string directory) : directory_(std::move(directory)) {}

  bool prepare(std::string& error) override {
    if (!model_.load(directory_)) {
      error = model_.lastError().empty() ? std::string("DeepFist model failed to load")
                                         : model_.lastError();
      return false;
    }
    return true;
  }

  void process(std::span<const float> samples, std::vector<CwTextChunk>& out) override {
    if (!finite(samples)) { reset(); return; }
    scratch_.clear();
    resampler_.process(samples, scratch_);
    if (scratch_.empty()) return;
    pieces_.clear();
    stream_.process(scratch_.data(), static_cast<int>(scratch_.size()), model_, &pieces_);
    for (const auto& piece : pieces_) out.push_back({piece.text, 1.0f - piece.confidence});
    if (stream_.failed()) {
      // An inference failure latches the stream; start over on fresh audio.
      stream_ = DeepFistStream(DeepFistStream::appParameters());
    }
  }

  void reset() override {
    resampler_.reset();
    stream_ = DeepFistStream(DeepFistStream::appParameters());
  }

  // DeepFist's keying-speed estimate only selects its commit guard; it is not
  // calibrated for display, so no speed is reported.

 private:
  std::string directory_;
  lyra::dsp::DeepFistModel model_;
  DeepFistStream stream_{DeepFistStream::appParameters()};
  RationalResampler resampler_ = makeResampler();
  std::vector<float> scratch_;
  std::vector<DeepFistCommitter::Piece> pieces_;
};

}  // namespace

std::unique_ptr<ICwDecoderBackend> createDeepCwBackend(const std::string& directory) {
  return std::make_unique<DeepCwBackend>(directory);
}

std::unique_ptr<ICwDecoderBackend> createDeepFistBackend(const std::string& directory) {
  return std::make_unique<DeepFistBackend>(directory);
}

}  // namespace shdigi::cw
