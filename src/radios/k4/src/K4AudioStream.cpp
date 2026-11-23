// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4AudioStream.hpp"

#include <cstddef>
#include <cstdlib>
#include <utility>

namespace shdigi::k4 {
namespace {
constexpr std::int64_t nanosecondsPerSecond{1'000'000'000};
constexpr std::int64_t maximumArrivalDriftNanoseconds{500'000'000};

std::int64_t durationNanoseconds(const std::size_t samples) {
  return static_cast<std::int64_t>(samples) * nanosecondsPerSecond /
         ReceiverPcmFrame::sampleRate;
}
}  // namespace

AudioStreamResult AudioStream::ingest(
    const std::span<const std::uint8_t> payload,
    const std::int64_t arrivalEpochNanoseconds) {
  AudioStreamResult result;
  if (arrivalEpochNanoseconds < 0 || payload.size() < 7) {
    result.error = "Invalid timestamp or K4 audio header";
    return result;
  }

  const auto sequence = payload[2];
  if (active_ && sequence != expectedSequence_) {
    const auto delta = static_cast<std::uint8_t>(sequence - expectedSequence_);
    result.pcm.discontinuity = true;
    result.pcm.droppedPackets = delta == 0 ? 0 : delta;
    decoder_.reset();
  }

  auto decoded = decoder_.decode(payload);
  if (!decoded) {
    active_ = false;
    decoder_.reset();
    result.error = std::move(decoded.error);
    return result;
  }

  const auto duration = durationNanoseconds(decoded.frame.main.size());
  const auto arrivalAnchoredStart = arrivalEpochNanoseconds >= duration
      ? arrivalEpochNanoseconds - duration : arrivalEpochNanoseconds;
  const bool clockDrifted = active_ && !result.pcm.discontinuity &&
      std::abs(arrivalAnchoredStart - nextSampleEpochNanoseconds_) >
          maximumArrivalDriftNanoseconds;
  if (clockDrifted) result.pcm.discontinuity = true;
  if (!active_ || result.pcm.discontinuity) {
    result.pcm.firstSampleEpochNanoseconds =
        arrivalAnchoredStart;
  } else {
    result.pcm.firstSampleEpochNanoseconds = nextSampleEpochNanoseconds_;
  }
  nextSampleEpochNanoseconds_ =
      result.pcm.firstSampleEpochNanoseconds + duration;
  expectedSequence_ = static_cast<std::uint8_t>(sequence + 1U);
  active_ = true;
  result.pcm.frame = std::move(decoded.frame);
  return result;
}

void AudioStream::reset() {
  decoder_.reset();
  nextSampleEpochNanoseconds_ = 0;
  expectedSequence_ = 0;
  active_ = false;
}

}  // namespace shdigi::k4
