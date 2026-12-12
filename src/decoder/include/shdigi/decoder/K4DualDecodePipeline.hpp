// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/decoder/ReceiverDecodePipeline.hpp"
#include "shdigi/core/RadioSession.hpp"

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

  [[nodiscard]] K4DualPipelineResult ingest(const RadioPcmFrame& frame);
  void setMainMode(DigitalMode mode);
  void setSubMode(DigitalMode mode);
  void setSubEnabled(bool enabled);
  void setApHypothesisProvider(bool mainReceiver, ApHypothesisProvider provider);
  void setPreviousPeriodDecoding(bool enabled) {
    main_.setPreviousPeriodDecoding(enabled);
    sub_.setPreviousPeriodDecoding(enabled);
  }
  // A receiver used by a non-slotted mode (CW) still returns its audio but
  // skips FT8/FT4 window accumulation and decoding.
  void setSlotDecodeEnabled(bool mainReceiver, bool enabled);
  void reset();

 private:
  bool subEnabled_{true};
  bool mainSlotDecode_{true};
  bool subSlotDecode_{true};
  ReceiverId mainReceiver_;
  ReceiverId subReceiver_;
  ReceiverDecodePipeline main_;
  ReceiverDecodePipeline sub_;
};

}  // namespace shdigi
