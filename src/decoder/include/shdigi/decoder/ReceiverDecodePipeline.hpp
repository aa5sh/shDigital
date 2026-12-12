// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/audio/PcmWindowAccumulator.hpp"
#include "shdigi/decoder/AsyncDecoder.hpp"

#include <functional>
#include <future>
#include <optional>
#include <vector>

namespace shdigi {

// Called on the ingesting thread when a window completes: the a priori
// hypotheses (QSO context) to try on that window's weak candidates.
using ApHypothesisProvider = std::function<std::vector<ApHypothesis>(DigitalMode)>;

struct PipelineIngestResult {
  bool discontinuity{false};
  bool rejectedFrame{false};
  bool decoderQueueFull{false};
  std::optional<std::future<DecodeBatch>> decode;
};

class ReceiverDecodePipeline {
 public:
  ReceiverDecodePipeline(ReceiverId receiver,
                         DigitalMode mode,
                         AsyncDecoder& decoder);

  [[nodiscard]] PipelineIngestResult ingest(const PcmFrameView& frame);
  void setMode(DigitalMode mode);
  void setApHypothesisProvider(ApHypothesisProvider provider);
  // WSJT-X "a7": try each station's expected next message (FT8).
  void setPreviousPeriodDecoding(bool enabled) { previousPeriodDecoding_ = enabled; }
  void reset();

 private:
  ApHypothesisProvider apProvider_;
  bool previousPeriodDecoding_{true};
  PcmWindowAccumulator accumulator_;
  AsyncDecoder& decoder_;
};

}  // namespace shdigi
