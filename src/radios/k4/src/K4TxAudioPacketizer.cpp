// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4TxAudioPacketizer.hpp"

#include <opus.h>

#include <algorithm>
#include <array>
#include <memory>

namespace shdigi::k4 {

TxPacketizeResult TxAudioPacketizer::packetize(
    const std::span<const float> waveform, const std::size_t firstSample,
    const std::uint8_t initialSequence) const {
  TxPacketizeResult result;
  if (waveform.empty() || firstSample >= waveform.size()) {
    result.error = "K4 TX waveform or starting offset is invalid";
    return result;
  }
  int opusError = OPUS_OK;
  using EncoderPtr = std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)>;
  EncoderPtr encoder(opus_encoder_create(12'000, 1, OPUS_APPLICATION_VOIP,
                                         &opusError), opus_encoder_destroy);
  if (!encoder || opusError != OPUS_OK) {
    result.error = "Could not create K4 TX Opus encoder: ";
    result.error += opus_strerror(opusError);
    return result;
  }
  opus_encoder_ctl(encoder.get(), OPUS_SET_BITRATE(24'000));
  opus_encoder_ctl(encoder.get(), OPUS_SET_VBR(1));

  const auto remaining = waveform.size() - firstSample;
  const auto packetCount = (remaining + frameSamples - 1) / frameSamples;
  result.packets.reserve(packetCount);
  std::array<float, frameSamples> pcm{};
  std::array<unsigned char, 1'500> encoded{};
  for (std::size_t packetIndex = 0; packetIndex < packetCount; ++packetIndex) {
    const auto sourceOffset = firstSample + packetIndex * frameSamples;
    const auto count = std::min(frameSamples, waveform.size() - sourceOffset);
    std::fill(pcm.begin(), pcm.end(), 0.0F);
    std::copy_n(waveform.begin() + static_cast<std::ptrdiff_t>(sourceOffset),
                count, pcm.begin());
    const int encodedBytes = opus_encode_float(
        encoder.get(), pcm.data(), static_cast<int>(frameSamples),
        encoded.data(), static_cast<opus_int32>(encoded.size()));
    if (encodedBytes <= 0) {
      result.packets.clear();
      result.error = "K4 TX Opus encoding failed: ";
      result.error += opus_strerror(encodedBytes);
      return result;
    }
    const auto sequence = static_cast<std::uint8_t>(initialSequence + packetIndex);
    Bytes payload{1, 1, sequence, 3,
                  static_cast<std::uint8_t>(frameSamples & 0xffU),
                  static_cast<std::uint8_t>(frameSamples >> 8U), 0};
    payload.insert(payload.end(), encoded.begin(),
                   encoded.begin() + encodedBytes);
    auto framed = FrameCodec::encode(payload);
    if (framed.empty()) {
      result.packets.clear();
      result.error = "K4 TX packet framing failed";
      return result;
    }
    result.packets.push_back({
        .sequence = sequence,
        .sourceSampleOffset = sourceOffset,
        .deadlineOffsetNanoseconds = static_cast<std::int64_t>(packetIndex) *
                                     packetDurationNanoseconds,
        .payload = std::move(payload),
        .framedPacket = std::move(framed)});
  }
  return result;
}

}  // namespace shdigi::k4
