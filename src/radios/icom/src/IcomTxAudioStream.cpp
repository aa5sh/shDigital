// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomTxAudioStream.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace shdigi::icom {

void TxAudioStream::fail(std::string error) {
  samples_.clear();
  error_ = std::move(error);
  state_ = TxAudioState::fault;
}

bool TxAudioStream::start(const std::span<const float> waveform,
    const std::uint32_t sampleRate, const double gain,
    const std::int64_t startNanoseconds, const std::uint32_t senderId,
    const std::uint32_t receiverId, const std::uint16_t initialAudioSequence) {
  if (state_ == TxAudioState::active) {
    fail("Cannot replace an active Icom TX waveform");
    return false;
  }
  samples_.clear();
  error_.clear();
  lastPoll_.reset();
  constexpr auto maximumDuration = 60'000'000'000LL;
  if (waveform.empty() || waveform.size() > maximumSamples || sampleRate != 12'000 ||
      !std::isfinite(gain) || gain < 0 || gain > 1 || startNanoseconds < 0 ||
      startNanoseconds > std::numeric_limits<std::int64_t>::max() - maximumDuration) {
    fail("Invalid Icom TX waveform, rate, gain, or start time");
    return false;
  }
  samples_.reserve(waveform.size());
  for (const auto sample : waveform) {
    if (!std::isfinite(sample) || sample < -1 || sample > 1) {
      fail("Icom TX waveform contains a non-finite or out-of-range sample");
      return false;
    }
    samples_.push_back(sample);
  }
  gain_ = gain;
  offset_ = 0;
  deadline_ = startNanoseconds;
  senderId_ = senderId;
  receiverId_ = receiverId;
  audioSequence_ = initialAudioSequence;
  state_ = TxAudioState::active;
  return true;
}

std::optional<Bytes> TxAudioStream::poll(const std::int64_t nowNanoseconds,
                                       const std::uint16_t transportSequence) {
  if (state_ != TxAudioState::active) return std::nullopt;
  if (nowNanoseconds < 0 || (lastPoll_ && nowNanoseconds < *lastPoll_)) {
    fail("Icom TX monotonic clock moved backwards");
    return std::nullopt;
  }
  lastPoll_ = nowNanoseconds;
  if (nowNanoseconds < deadline_) return std::nullopt;
  if (offset_ == samples_.size()) {
    samples_.clear();
    state_ = TxAudioState::complete;
    return std::nullopt;
  }
  // A missed frame aborts rather than bursting delayed audio onto the network.
  if (nowNanoseconds - deadline_ >= frameNanoseconds) {
    fail("Icom TX audio missed its packet deadline");
    return std::nullopt;
  }
  std::array<std::int16_t, NetworkPacketCodec::transmitSamplesPerPacket> frame{};
  const auto count = std::min(frame.size(), samples_.size() - offset_);
  for (std::size_t i = 0; i < count; ++i) {
    const auto scaled = std::lround(static_cast<double>(samples_[offset_ + i]) * gain_ * 32768.0);
    frame[i] = static_cast<std::int16_t>(std::clamp(scaled, -32768L, 32767L));
  }
  auto packet = NetworkPacketCodec::transmitAudioPacket(
      frame, transportSequence, audioSequence_, senderId_, receiverId_);
  ++audioSequence_;
  offset_ += count;
  deadline_ += frameNanoseconds;
  return packet;
}

bool TxAudioStream::setGain(double gain) {
  if (state_ != TxAudioState::active || !std::isfinite(gain) || gain < 0 || gain > 1)
    return false;
  gain_ = gain;
  return true;
}

void TxAudioStream::cancel() {
  samples_.clear();
  if (state_ == TxAudioState::active) state_ = TxAudioState::cancelled;
}

std::optional<std::int64_t> TxAudioStream::nextDeadline() const {
  return state_ == TxAudioState::active ? std::optional(deadline_) : std::nullopt;
}

}  // namespace shdigi::icom
