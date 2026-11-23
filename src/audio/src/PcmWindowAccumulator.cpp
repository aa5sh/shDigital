// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/audio/PcmWindowAccumulator.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace shdigi {
namespace {
constexpr std::uint32_t kSampleRate = 12'000;
constexpr std::int64_t kNanosecondsPerSecond = 1'000'000'000;

std::int64_t floorToSlot(const std::int64_t epoch,
                         const std::int64_t slotDuration) {
  auto quotient = epoch / slotDuration;
  if (epoch < 0 && epoch % slotDuration != 0) --quotient;
  return quotient * slotDuration;
}
}  // namespace

PcmWindowAccumulator::PcmWindowAccumulator(ReceiverId receiver,
                                           const DigitalMode mode)
    : receiver_(std::move(receiver)), mode_(mode), timing_(timing(mode)) {
  if (receiver_.empty()) throw std::invalid_argument("receiver must not be empty");
}

PcmWindowAccumulator::ModeTiming PcmWindowAccumulator::timing(
    const DigitalMode mode) {
  // FT2: 3.75 s slots; the 2.52 s frame (after 0.3 s lead) ends by 2.82 s,
  // so decode at 3.0 s to leave time to answer in the next slot.
  if (mode == DigitalMode::ft2) {
    return {.slotNanoseconds = 3'750'000'000,
            .windowSamples = 45'000,
            .minimumCapturedSamples = 30'240,
            .earlyReadySamples = 36'000};
  }
  if (mode == DigitalMode::ft4) {
    return {.slotNanoseconds = 7'500'000'000,
            .windowSamples = 90'000,
            .minimumCapturedSamples = 60'480,
            .earlyReadySamples = 72'000};
  }
  return {.slotNanoseconds = 15'000'000'000,
          .windowSamples = 180'000,
          .minimumCapturedSamples = 150'000,
          .earlyReadySamples = 162'000};
}

void PcmWindowAccumulator::beginSlot(const std::int64_t slotStart) {
  slotStart_ = slotStart;
  samples_.assign(timing_.windowSamples, 0.0F);
  capturedSamples_ = 0;
  highestWrittenSample_ = 0;
  emitted_ = false;
  active_ = true;
}

std::optional<CompletedPcmWindow> PcmWindowAccumulator::finishIfReady() {
  if (!active_ || emitted_ ||
      capturedSamples_ < timing_.minimumCapturedSamples ||
      highestWrittenSample_ < timing_.earlyReadySamples) {
    return std::nullopt;
  }
  emitted_ = true;
  return CompletedPcmWindow{.receiver = receiver_,
                            .mode = mode_,
                            .sequence = nextSequence_++,
                            .slotStartEpochNanoseconds = slotStart_,
                            .capturedSamples = capturedSamples_,
                            .samples = samples_};
}

WindowIngestResult PcmWindowAccumulator::ingest(const PcmFrameView& frame) {
  WindowIngestResult result;
  if (frame.receiver != receiver_ || frame.sampleRate != kSampleRate ||
      frame.samples.empty() || frame.firstSampleEpochNanoseconds < 0) {
    result.rejected = true;
    return result;
  }

  const auto sampleNanoseconds =
      static_cast<double>(kNanosecondsPerSecond) / kSampleRate;
  if (active_) {
    const auto tolerance = static_cast<std::int64_t>(std::ceil(sampleNanoseconds * 2.0));
    if (std::abs(frame.firstSampleEpochNanoseconds - expectedNextSampleTime_) > tolerance) {
      result.discontinuity = true;
      beginSlot(floorToSlot(frame.firstSampleEpochNanoseconds,
                            timing_.slotNanoseconds));
    }
  } else {
    beginSlot(floorToSlot(frame.firstSampleEpochNanoseconds,
                          timing_.slotNanoseconds));
  }

  for (std::size_t inputIndex = 0; inputIndex < frame.samples.size(); ++inputIndex) {
    const auto sampleTime = frame.firstSampleEpochNanoseconds +
        static_cast<std::int64_t>(std::llround(inputIndex * sampleNanoseconds));
    const auto sampleSlot = floorToSlot(sampleTime, timing_.slotNanoseconds);
    if (sampleSlot != slotStart_) {
      if (!result.completedWindow) result.completedWindow = finishIfReady();
      beginSlot(sampleSlot);
    }
    const auto offsetNanoseconds = sampleTime - slotStart_;
    const auto outputIndex = static_cast<std::uint32_t>(std::llround(
        static_cast<double>(offsetNanoseconds) * kSampleRate /
        kNanosecondsPerSecond));
    if (outputIndex >= timing_.windowSamples) continue;
    samples_[outputIndex] = frame.samples[inputIndex];
    ++capturedSamples_;
    highestWrittenSample_ = std::max(highestWrittenSample_, outputIndex + 1);
  }

  expectedNextSampleTime_ = frame.firstSampleEpochNanoseconds +
      static_cast<std::int64_t>(std::llround(frame.samples.size() * sampleNanoseconds));
  if (!result.completedWindow) result.completedWindow = finishIfReady();
  return result;
}

void PcmWindowAccumulator::setMode(const DigitalMode mode) {
  if (mode_ == mode) return;
  mode_ = mode;
  timing_ = timing(mode);
  reset();
}

void PcmWindowAccumulator::reset() {
  samples_.clear();
  slotStart_ = 0;
  expectedNextSampleTime_ = 0;
  capturedSamples_ = 0;
  highestWrittenSample_ = 0;
  active_ = false;
  emitted_ = false;
}

}  // namespace shdigi
