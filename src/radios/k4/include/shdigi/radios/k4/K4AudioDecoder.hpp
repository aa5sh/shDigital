// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace shdigi::k4 {

struct AudioPacketMetadata {
  std::uint8_t version{};
  std::uint8_t sequence{};
  std::uint8_t encodingMode{};
  std::uint16_t frameSamples{};
  std::uint8_t sampleRateCode{};
};

struct ReceiverPcmFrame {
  static constexpr int sampleRate{12'000};

  AudioPacketMetadata metadata;
  std::vector<float> main;
  std::vector<float> sub;
};

struct AudioDecodeResult {
  ReceiverPcmFrame frame;
  std::string error;

  [[nodiscard]] explicit operator bool() const noexcept { return error.empty(); }
};

// Decodes K4 type-1 audio payloads. A decoder instance owns the state of one
// ordered K4 audio stream and must not be called concurrently.
class AudioDecoder {
 public:
  AudioDecoder();
  ~AudioDecoder();
  AudioDecoder(AudioDecoder&&) noexcept;
  AudioDecoder& operator=(AudioDecoder&&) noexcept;
  AudioDecoder(const AudioDecoder&) = delete;
  AudioDecoder& operator=(const AudioDecoder&) = delete;

  [[nodiscard]] AudioDecodeResult decode(std::span<const std::uint8_t> payload);
  void reset();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace shdigi::k4
