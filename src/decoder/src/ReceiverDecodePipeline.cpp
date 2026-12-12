// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/ReceiverDecodePipeline.hpp"

#include <utility>

namespace shdigi {

ReceiverDecodePipeline::ReceiverDecodePipeline(ReceiverId receiver,
                                               const DigitalMode mode,
                                               AsyncDecoder& decoder)
    : accumulator_(std::move(receiver), mode), decoder_(decoder) {}

PipelineIngestResult ReceiverDecodePipeline::ingest(const PcmFrameView& frame) {
  auto windowResult = accumulator_.ingest(frame);
  PipelineIngestResult result{.discontinuity = windowResult.discontinuity,
                              .rejectedFrame = windowResult.rejected,
                              .decoderQueueFull = false,
                              .decode = std::nullopt};
  if (!windowResult.completedWindow) return result;

  auto& window = *windowResult.completedWindow;
  auto apHypotheses = apProvider_ ? apProvider_(window.mode) : std::vector<ApHypothesis>{};
  result.decode = decoder_.submit({.receiver = std::move(window.receiver),
                                   .windowSequence = window.sequence,
                                   .slotStartEpochNanoseconds =
                                       window.slotStartEpochNanoseconds,
                                   .mode = window.mode,
                                   .samples = std::move(window.samples),
                                   .apHypotheses = std::move(apHypotheses),
                                   .previousPeriodDecoding = previousPeriodDecoding_});
  result.decoderQueueFull = !result.decode.has_value();
  return result;
}

void ReceiverDecodePipeline::setMode(const DigitalMode mode) {
  accumulator_.setMode(mode);
}

void ReceiverDecodePipeline::setApHypothesisProvider(ApHypothesisProvider provider) {
  apProvider_ = std::move(provider);
}

void ReceiverDecodePipeline::reset() { accumulator_.reset(); }

}  // namespace shdigi
