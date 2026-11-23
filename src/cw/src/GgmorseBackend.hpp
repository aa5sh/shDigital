// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/cw/CwDecoderBackend.hpp"

#include <memory>

class GGMorse;

namespace shdigi::cw {

class GgmorseBackend final : public ICwDecoderBackend {
 public:
  GgmorseBackend();
  ~GgmorseBackend() override;

  bool prepare(std::string& error) override;
  void process(std::span<const float> samples12k, std::vector<CwTextChunk>& out) override;
  void reset() override;
  void applySettings(const CwDecodeSettings& settings) override;
  [[nodiscard]] bool supportsTuning() const override { return true; }
  [[nodiscard]] float estimatedPitchHz() const override { return pitch_; }
  [[nodiscard]] float estimatedSpeedWpm() const override { return speed_; }

  // Input samples consumed per ggmorse frame at 12 kHz.
  [[nodiscard]] static int frameSamples();

 private:
  void createEngine();

  std::unique_ptr<GGMorse> engine_;
  std::vector<float> pending_;
  CwDecodeSettings settings_;
  bool settingsDirty_{true};
  float pitch_{0.0f};
  float speed_{0.0f};
};

}  // namespace shdigi::cw
