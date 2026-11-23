// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace shdigi {

struct PcmFrameView {
  ReceiverId receiver;
  std::uint32_t sampleRate{12'000};
  std::int64_t firstSampleEpochNanoseconds{0};
  std::span<const float> samples;
};

struct CompletedPcmWindow {
  ReceiverId receiver;
  DigitalMode mode{DigitalMode::ft8};
  std::uint64_t sequence{0};
  std::int64_t slotStartEpochNanoseconds{0};
  std::uint32_t capturedSamples{0};
  std::vector<float> samples;
};

struct WindowIngestResult {
  std::optional<CompletedPcmWindow> completedWindow;
  bool discontinuity{false};
  bool rejected{false};
};

class PcmWindowAccumulator {
 public:
  explicit PcmWindowAccumulator(ReceiverId receiver,
                                DigitalMode mode = DigitalMode::ft8);

  [[nodiscard]] WindowIngestResult ingest(const PcmFrameView& frame);
  void setMode(DigitalMode mode);
  void reset();

  [[nodiscard]] const ReceiverId& receiver() const noexcept { return receiver_; }
  [[nodiscard]] DigitalMode mode() const noexcept { return mode_; }

 private:
  struct ModeTiming {
    std::int64_t slotNanoseconds;
    std::uint32_t windowSamples;
    std::uint32_t minimumCapturedSamples;
    std::uint32_t earlyReadySamples;
  };

  [[nodiscard]] static ModeTiming timing(DigitalMode mode);
  void beginSlot(std::int64_t slotStart);
  [[nodiscard]] std::optional<CompletedPcmWindow> finishIfReady();

  ReceiverId receiver_;
  DigitalMode mode_;
  ModeTiming timing_;
  std::vector<float> samples_;
  std::int64_t slotStart_{0};
  std::int64_t expectedNextSampleTime_{0};
  std::uint32_t capturedSamples_{0};
  std::uint32_t highestWrittenSample_{0};
  std::uint64_t nextSequence_{1};
  bool active_{false};
  bool emitted_{false};
};

}  // namespace shdigi
