// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioSession.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace shdigi::icom {

using Bytes = std::vector<std::uint8_t>;
inline constexpr std::uint8_t controllerAddress{0xe0};
inline constexpr std::uint8_t ic705Address{0xa4};

struct CivFrame {
  std::uint8_t destination{};
  std::uint8_t source{};
  std::uint8_t command{};
  Bytes data;
};

class CivCodec {
 public:
  void append(std::span<const std::uint8_t> bytes);
  [[nodiscard]] std::optional<CivFrame> takeFrame();
  void reset();

  [[nodiscard]] static Bytes buildFrame(std::uint8_t destination,
                                        std::uint8_t command,
                                        std::span<const std::uint8_t> data = {});
  [[nodiscard]] static Bytes frequencyQuery(std::uint8_t destination);
  [[nodiscard]] static Bytes transmitStateQuery(std::uint8_t destination);
  [[nodiscard]] static Bytes splitQuery(std::uint8_t destination);
  [[nodiscard]] static Bytes configuredPowerQuery(std::uint8_t destination);
  [[nodiscard]] static Bytes dataInputQuery(std::uint8_t destination);
  [[nodiscard]] static Bytes modeQuery(std::uint8_t destination);
  [[nodiscard]] static Bytes dataModeQuery(std::uint8_t destination);
  [[nodiscard]] static Bytes meterQuery(std::uint8_t destination,
                                        std::uint8_t selector);
  [[nodiscard]] static Bytes encodeFrequency(std::uint64_t frequencyHz,
                                             std::size_t byteCount = 5);
  [[nodiscard]] static std::optional<std::uint64_t> decodeFrequency(
      std::span<const std::uint8_t> data);
  [[nodiscard]] static std::optional<double> ic705SignalDbAboveS9(int raw);
  [[nodiscard]] static std::optional<double> ic705ConfiguredPowerWatts(int raw);
  [[nodiscard]] static std::optional<double> ic705Swr(int raw);
  [[nodiscard]] static std::optional<double> ic705AlcFraction(int raw);
  [[nodiscard]] static std::optional<double> ic705ForwardPowerWatts(int raw);
  [[nodiscard]] static std::optional<int> decodeMeterValue(
      std::span<const std::uint8_t> data);

 private:
  Bytes buffer_;
};

// Reassembles Icom scope waveform data (CI-V 27 00, sent once 27 10 01 and
// 27 11 01 are set). Each message: 00, division (BCD), divisions (BCD); the
// first division adds mode (00 centre, 01 fixed), two frequencies (centre and
// half span, or low and high edge) and an out-of-range flag. Waveform points
// are 0-160. Over WLAN all of it comes in one message; over USB in 11.
class ScopeAssembler {
 public:
  [[nodiscard]] std::optional<RadioPanadapterFrame> accept(const CivFrame& frame);
  void reset();

 private:
  std::optional<std::uint64_t> lowHz_, highHz_;
  int expected_{};
  int next_{};
  std::vector<float> levels_;
};

}  // namespace shdigi::icom
