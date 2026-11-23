// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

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
};

}  // namespace shdigi::k4
