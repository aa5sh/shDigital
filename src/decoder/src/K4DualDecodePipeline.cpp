// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/K4DualDecodePipeline.hpp"

#include <algorithm>
#include <utility>

namespace shdigi {

K4DualDecodePipeline::K4DualDecodePipeline(
    AsyncDecoder& decoder, ReceiverId mainReceiver, ReceiverId subReceiver,
    const DigitalMode mainMode, const DigitalMode subMode)
    : mainReceiver_(std::move(mainReceiver)),
      subReceiver_(std::move(subReceiver)),
      main_(mainReceiver_, mainMode, decoder),
      sub_(subReceiver_, subMode, decoder) {}

K4DualPipelineResult K4DualDecodePipeline::ingest(
    const RadioPcmFrame& frame) {
  K4DualPipelineResult result;
  if (frame.sampleRate != 12'000 || frame.main.empty()) {
    result.audioError = "Unsupported or empty radio PCM frame";
    return result;
  }

  result.audioDiscontinuity = frame.discontinuity;
  result.droppedAudioPackets = static_cast<std::uint8_t>(
      std::min<std::uint32_t>(frame.droppedPackets, 255));
  if (frame.discontinuity) {
    main_.reset();
    sub_.reset();
  }
  const auto timestamp = frame.firstSampleEpochNanoseconds;
  if (mainSlotDecode_) result.main = main_.ingest({.receiver = mainReceiver_,
                              .firstSampleEpochNanoseconds = timestamp,
                              .samples = frame.main});
  if (subEnabled_ && subSlotDecode_) result.sub = sub_.ingest({.receiver = subReceiver_,
                            .firstSampleEpochNanoseconds = timestamp,
                            .samples = frame.sub});
  result.mainAudio = frame.main;
  if (subEnabled_) result.subAudio = frame.sub;
  return result;
}

void K4DualDecodePipeline::setApHypothesisProvider(const bool mainReceiver,
                                                   ApHypothesisProvider provider) {
  (mainReceiver ? main_ : sub_).setApHypothesisProvider(std::move(provider));
}

void K4DualDecodePipeline::setSubEnabled(bool enabled) {
  subEnabled_ = enabled;
  sub_.reset();
}

void K4DualDecodePipeline::setSlotDecodeEnabled(const bool mainReceiver,
                                                const bool enabled) {
  if (mainReceiver) {
    mainSlotDecode_ = enabled;
    main_.reset();
  } else {
    subSlotDecode_ = enabled;
    sub_.reset();
  }
}

void K4DualDecodePipeline::setMainMode(const DigitalMode mode) {
  main_.setMode(mode);
}

void K4DualDecodePipeline::setSubMode(const DigitalMode mode) {
  sub_.setMode(mode);
}

void K4DualDecodePipeline::reset() {
  main_.reset();
  sub_.reset();
}

}  // namespace shdigi
