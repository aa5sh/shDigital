// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/audio/PcmWindowAccumulator.hpp"
#include "shdigi/decoder/AsyncDecoder.hpp"

#include <future>
#include <optional>

namespace shdigi {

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
  void reset();

 private:
  PcmWindowAccumulator accumulator_;
  AsyncDecoder& decoder_;
};

}  // namespace shdigi
