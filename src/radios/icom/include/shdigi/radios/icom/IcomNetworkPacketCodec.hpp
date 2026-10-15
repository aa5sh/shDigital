// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/radios/icom/IcomCivCodec.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace shdigi::icom {

class NetworkPacketCodec {
 public:
  static constexpr std::size_t controlPacketSize{16};
  static constexpr std::size_t loginPacketSize{128};
  static constexpr std::size_t streamRequestPacketSize{144};
  static constexpr std::uint8_t lpcm16Codec{4};

  [[nodiscard]] static Bytes controlPacket(std::uint16_t type,
                                           std::uint16_t sequence,
                                           std::uint32_t senderId,
                                           std::uint32_t receiverId);
  [[nodiscard]] static Bytes loginPacket(
      std::string_view username, std::string_view password,
      std::string_view clientName, std::uint16_t sequence,
      std::uint16_t innerSequence, std::uint16_t tokenRequest,
      std::uint32_t senderId, std::uint32_t receiverId);
  [[nodiscard]] static Bytes receiveStreamRequest(
      std::string_view username, std::string_view deviceName,
      std::span<const std::uint8_t> identity, std::uint16_t sequence,
      std::uint16_t innerSequence, std::uint16_t tokenRequest,
      std::uint32_t token, std::uint16_t civLocalPort,
      std::uint16_t audioLocalPort, std::uint32_t senderId,
      std::uint32_t receiverId);
  [[nodiscard]] static Bytes obfuscateCredential(std::string_view value);
  [[nodiscard]] static std::uint16_t littleEndian16(
      std::span<const std::uint8_t> packet, std::size_t offset);
  [[nodiscard]] static std::uint32_t littleEndian32(
      std::span<const std::uint8_t> packet, std::size_t offset);
  [[nodiscard]] static std::uint16_t bigEndian16(
      std::span<const std::uint8_t> packet, std::size_t offset);
};

}  // namespace shdigi::icom
