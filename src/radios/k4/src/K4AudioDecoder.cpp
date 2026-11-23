// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4AudioDecoder.hpp"

#include <opus.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace shdigi::k4 {
namespace {
constexpr std::size_t headerSize{7};
constexpr int channelCount{2};
constexpr int maximumFrameCount{1'440};
constexpr float k4Gain{32.0F};

std::int16_t readI16Le(const std::uint8_t* bytes) {
  const std::uint16_t raw = static_cast<std::uint16_t>(
      static_cast<std::uint16_t>(bytes[0]) |
      (static_cast<std::uint16_t>(bytes[1]) << 8U));
  return std::bit_cast<std::int16_t>(raw);
}

std::int32_t readI32Le(const std::uint8_t* bytes) {
  const auto raw = static_cast<std::uint32_t>(bytes[0]) |
                   (static_cast<std::uint32_t>(bytes[1]) << 8U) |
                   (static_cast<std::uint32_t>(bytes[2]) << 16U) |
                   (static_cast<std::uint32_t>(bytes[3]) << 24U);
  return std::bit_cast<std::int32_t>(raw);
}

void splitStereo(const std::span<const float> interleaved,
                 ReceiverPcmFrame& frame) {
  const auto count = interleaved.size() / channelCount;
  frame.main.resize(count);
  frame.sub.resize(count);
  for (std::size_t index = 0; index < count; ++index) {
    frame.main[index] = interleaved[index * 2];
    frame.sub[index] = interleaved[index * 2 + 1];
  }
}
}  // namespace

struct AudioDecoder::Impl {
  OpusDecoder* opus{};

  ~Impl() {
    if (opus != nullptr) opus_decoder_destroy(opus);
  }

  bool ensureOpus(std::string& error) {
    if (opus != nullptr) return true;
    int code = OPUS_OK;
    opus = opus_decoder_create(ReceiverPcmFrame::sampleRate, channelCount, &code);
    if (opus == nullptr || code != OPUS_OK) {
      error = "Could not create the K4 Opus decoder: ";
      error += opus_strerror(code);
      return false;
    }
    return true;
  }

  void reset() {
    if (opus != nullptr) opus_decoder_ctl(opus, OPUS_RESET_STATE);
  }
};

AudioDecoder::AudioDecoder() : impl_(std::make_unique<Impl>()) {}
AudioDecoder::~AudioDecoder() = default;
AudioDecoder::AudioDecoder(AudioDecoder&&) noexcept = default;
AudioDecoder& AudioDecoder::operator=(AudioDecoder&&) noexcept = default;

AudioDecodeResult AudioDecoder::decode(
    const std::span<const std::uint8_t> payload) {
  AudioDecodeResult result;
  if (payload.size() <= headerSize || payload[0] != 1) {
    result.error = "Invalid K4 audio payload";
    return result;
  }

  result.frame.metadata.version = payload[1];
  result.frame.metadata.sequence = payload[2];
  result.frame.metadata.encodingMode = payload[3];
  result.frame.metadata.frameSamples = static_cast<std::uint16_t>(payload[4]) |
      (static_cast<std::uint16_t>(payload[5]) << 8U);
  result.frame.metadata.sampleRateCode = payload[6];
  if (result.frame.metadata.version != 1 ||
      result.frame.metadata.sampleRateCode != 0 ||
      result.frame.metadata.frameSamples == 0 ||
      result.frame.metadata.frameSamples > maximumFrameCount) {
    result.error = "Unsupported K4 audio header";
    return result;
  }
  const auto audio = payload.subspan(headerSize);
  std::vector<float> interleaved;

  if (payload[3] == 2 || payload[3] == 3) {
    if (audio.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        !impl_->ensureOpus(result.error)) {
      if (result.error.empty()) result.error = "K4 Opus packet is too large";
      return result;
    }
    const int reported = opus_packet_get_nb_samples(
        audio.data(), static_cast<opus_int32>(audio.size()),
        ReceiverPcmFrame::sampleRate);
    if (reported <= 0 || reported > maximumFrameCount) {
      result.error = "Invalid K4 Opus packet duration";
      return result;
    }
    interleaved.resize(static_cast<std::size_t>(maximumFrameCount * channelCount));
    const int decoded = opus_decode_float(
        impl_->opus, audio.data(), static_cast<opus_int32>(audio.size()),
        interleaved.data(), maximumFrameCount, 0);
    if (decoded < 0) {
      result.error = "K4 Opus decode failed: ";
      result.error += opus_strerror(decoded);
      return result;
    }
    interleaved.resize(static_cast<std::size_t>(decoded * channelCount));
    for (auto& sample : interleaved) sample *= k4Gain;
  } else if (payload[3] == 1) {
    const auto frames = std::min<std::size_t>(maximumFrameCount, audio.size() / 4);
    if (frames == 0) {
      result.error = "Empty K4 raw-16 audio packet";
      return result;
    }
    interleaved.resize(frames * channelCount);
    for (std::size_t index = 0; index < interleaved.size(); ++index)
      interleaved[index] = static_cast<float>(readI16Le(audio.data() + index * 2)) /
                           32768.0F * k4Gain;
  } else if (payload[3] == 0) {
    const auto frames = std::min<std::size_t>(maximumFrameCount, audio.size() / 8);
    if (frames == 0) {
      result.error = "Empty K4 raw-32 audio packet";
      return result;
    }
    interleaved.resize(frames * channelCount);
    for (std::size_t index = 0; index < interleaved.size(); ++index)
      interleaved[index] = static_cast<float>(readI32Le(audio.data() + index * 4)) /
                           8'388'608.0F * k4Gain;
  } else {
    result.error = "Unsupported K4 audio encoding mode";
    return result;
  }

  splitStereo(interleaved, result.frame);
  if (result.frame.main.size() != result.frame.metadata.frameSamples) {
    result.frame.main.clear();
    result.frame.sub.clear();
    result.error = "K4 audio frame count does not match its header";
  }
  return result;
}

void AudioDecoder::reset() { impl_->reset(); }

}  // namespace shdigi::k4
