// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/decoder/ReceiverDecodePipeline.hpp"
#include "shdigi/radios/k4/K4AudioStream.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace shdigi {

struct K4DualPipelineResult {
  std::vector<float> mainAudio;
  std::vector<float> subAudio;
  PipelineIngestResult main;
  PipelineIngestResult sub;
  std::string audioError;
  std::uint8_t droppedAudioPackets{};
  bool audioDiscontinuity{};

  [[nodiscard]] explicit operator bool() const noexcept {
    return audioError.empty();
  }
};

class K4DualDecodePipeline {
 public:
  K4DualDecodePipeline(AsyncDecoder& decoder,
                       ReceiverId mainReceiver = "k4.main",
                       ReceiverId subReceiver = "k4.sub",
                       DigitalMode mainMode = DigitalMode::ft8,
                       DigitalMode subMode = DigitalMode::ft8);

  [[nodiscard]] K4DualPipelineResult ingest(
      std::span<const std::uint8_t> audioPayload,
      std::int64_t arrivalEpochNanoseconds);
  void setMainMode(DigitalMode mode);
  void setSubMode(DigitalMode mode);
  void setSubEnabled(bool enabled);
  void reset();

 private:
  bool subEnabled_{true};
  ReceiverId mainReceiver_;
  ReceiverId subReceiver_;
  k4::AudioStream stream_;
  ReceiverDecodePipeline main_;
  ReceiverDecodePipeline sub_;
};

}  // namespace shdigi
