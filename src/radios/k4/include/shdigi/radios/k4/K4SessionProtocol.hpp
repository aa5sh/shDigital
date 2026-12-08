// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioSession.hpp"
#include "shdigi/radios/k4/K4FrameCodec.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace shdigi::k4 {

enum class PayloadType : std::uint8_t { cat = 0, audio = 1, pan = 2, miniPan = 3 };

class SessionProtocol {
 public:
  static constexpr unsigned short defaultPort{9205};

  [[nodiscard]] static bool validAuthenticationHash(std::string_view hash);
  [[nodiscard]] static Bytes encodeCat(std::string_view command);
  [[nodiscard]] static std::vector<std::string_view> startupCommands();
  [[nodiscard]] static std::optional<PayloadType> payloadType(
      std::span<const std::uint8_t> payload);
  // PAN (type 2) payload: 27-byte header (receiver at 4, centre Hz int64 LE
  // at 11, span in kHz int32 LE at 19), then one byte per bin, dBm = byte - 162.
  [[nodiscard]] static std::optional<RadioPanadapterFrame> decodePanadapter(
      std::span<const std::uint8_t> payload);
};

}  // namespace shdigi::k4
