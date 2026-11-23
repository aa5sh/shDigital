// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace shdigi::k4 {

struct DiscoveryResponse {
  std::string protocol;
  std::string radioId;
  std::string reportedAddress;
  std::string serialNumber;
  std::string sourceAddress;
  std::string raw;

  [[nodiscard]] std::string displayName() const;
};

class DiscoveryCodec {
 public:
  static constexpr std::string_view requestPayload{"findk4"};
  static constexpr unsigned short port{9100};

  [[nodiscard]] static std::optional<DiscoveryResponse> decode(
      std::string_view datagram, std::string_view sourceAddress);
};

}  // namespace shdigi::k4
