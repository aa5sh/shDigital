// SPDX-License-Identifier: Apache-2.0
#include "shdigi/decoder/K4DualDecodePipeline.hpp"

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
    const std::span<const std::uint8_t> audioPayload,
    const std::int64_t arrivalEpochNanoseconds) {
  K4DualPipelineResult result;
  auto audio = stream_.ingest(audioPayload, arrivalEpochNanoseconds);
  if (!audio) {
    result.audioError = std::move(audio.error);
    return result;
  }

  result.audioDiscontinuity = audio.pcm.discontinuity;
  result.droppedAudioPackets = audio.pcm.droppedPackets;
  if (audio.pcm.discontinuity) {
    main_.reset();
    sub_.reset();
  }
  const auto timestamp = audio.pcm.firstSampleEpochNanoseconds;
  result.main = main_.ingest({.receiver = mainReceiver_,
                              .firstSampleEpochNanoseconds = timestamp,
                              .samples = audio.pcm.frame.main});
  if (subEnabled_) result.sub = sub_.ingest({.receiver = subReceiver_,
                            .firstSampleEpochNanoseconds = timestamp,
                            .samples = audio.pcm.frame.sub});
  result.mainAudio = std::move(audio.pcm.frame.main);
  if (subEnabled_) result.subAudio = std::move(audio.pcm.frame.sub);
  return result;
}

void K4DualDecodePipeline::setSubEnabled(bool enabled) {
  subEnabled_ = enabled;
  sub_.reset();
}

void K4DualDecodePipeline::setMainMode(const DigitalMode mode) {
  main_.setMode(mode);
}

void K4DualDecodePipeline::setSubMode(const DigitalMode mode) {
  sub_.setMode(mode);
}

void K4DualDecodePipeline::reset() {
  stream_.reset();
  main_.reset();
  sub_.reset();
}

}  // namespace shdigi
