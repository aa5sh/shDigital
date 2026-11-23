// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomNetworkPacketCodec.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace shdigi::icom {
namespace {
constexpr std::string_view credentialMapHex =
    "475D4C42662023464E57453D677660416239592D687E7C657D4929727378216E5A"
    "5E4A3E712C2A543C3A634F437527795B3570486B566F34326C30616D7B2F4B64"
    "382B2E50403F55333725772426746A28534D69225C443136583B7A515F52";

int hexValue(const char value) {
  if (value >= '0' && value <= '9') return value - '0';
  if (value >= 'A' && value <= 'F') return value - 'A' + 10;
  return -1;
}
void putLe16(Bytes& out, std::size_t at, std::uint16_t value) {
  out[at] = static_cast<std::uint8_t>(value);
  out[at + 1] = static_cast<std::uint8_t>(value >> 8U);
}
void putLe32(Bytes& out, std::size_t at, std::uint32_t value) {
  for (int index = 0; index < 4; ++index)
    out[at + index] = static_cast<std::uint8_t>(value >> (index * 8));
}
void putBe16(Bytes& out, std::size_t at, std::uint16_t value) {
  out[at] = static_cast<std::uint8_t>(value >> 8U);
  out[at + 1] = static_cast<std::uint8_t>(value);
}
void putBe32(Bytes& out, std::size_t at, std::uint32_t value) {
  for (int index = 0; index < 4; ++index)
    out[at + index] = static_cast<std::uint8_t>(value >> ((3 - index) * 8));
}
void putFixed(Bytes& out, std::size_t at, std::size_t maximum,
              std::span<const std::uint8_t> value) {
  const auto count = std::min(maximum, value.size());
  std::copy_n(value.begin(), count, out.begin() + static_cast<std::ptrdiff_t>(at));
}
void putText(Bytes& out, std::size_t at, std::size_t maximum,
             std::string_view value) {
  putFixed(out, at, maximum, std::span(
      reinterpret_cast<const std::uint8_t*>(value.data()), value.size()));
}
}  // namespace

Bytes NetworkPacketCodec::transmitAudioPacket(
    const std::span<const std::int16_t> samples, const std::uint16_t sequence,
    const std::uint16_t audioSequence, const std::uint32_t senderId,
    const std::uint32_t receiverId) {
  if (samples.size() != transmitSamplesPerPacket) return {};
  constexpr std::size_t headerSize = 24;
  const auto payloadSize = samples.size() * 2;
  Bytes packet(headerSize + payloadSize);
  putLe32(packet, 0, static_cast<std::uint32_t>(packet.size()));
  putLe16(packet, 6, sequence);
  putLe32(packet, 8, senderId);
  putLe32(packet, 12, receiverId);
  putLe16(packet, 16, 0x0080);  // Icom transmit LPCM identifier.
  putBe16(packet, 18, audioSequence);
  putBe16(packet, 22, static_cast<std::uint16_t>(payloadSize));
  for (std::size_t i = 0; i < samples.size(); ++i)
    putLe16(packet, headerSize + i * 2, static_cast<std::uint16_t>(samples[i]));
  return packet;
}

Bytes NetworkPacketCodec::controlPacket(const std::uint16_t type,
                                        const std::uint16_t sequence,
                                        const std::uint32_t senderId,
                                        const std::uint32_t receiverId) {
  Bytes packet(controlPacketSize);
  putLe32(packet, 0, static_cast<std::uint32_t>(controlPacketSize));
  putLe16(packet, 4, type);
  putLe16(packet, 6, sequence);
  putLe32(packet, 8, senderId);
  putLe32(packet, 12, receiverId);
  return packet;
}

Bytes NetworkPacketCodec::obfuscateCredential(const std::string_view value) {
  Bytes result;
  const auto count = std::min<std::size_t>(16, value.size());
  result.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    int position = static_cast<unsigned char>(value[index]) +
                   static_cast<int>(index);
    if (position > 126) position = 32 + (position % 127);
    if (position < 32 || position > 126) return {};
    const auto mapIndex = static_cast<std::size_t>(position - 32) * 2;
    const int high = hexValue(credentialMapHex[mapIndex]);
    const int low = hexValue(credentialMapHex[mapIndex + 1]);
    if (high < 0 || low < 0) return {};
    result.push_back(static_cast<std::uint8_t>((high << 4) | low));
  }
  return result;
}

Bytes NetworkPacketCodec::loginPacket(
    const std::string_view username, const std::string_view password,
    const std::string_view clientName, const std::uint16_t sequence,
    const std::uint16_t innerSequence, const std::uint16_t tokenRequest,
    const std::uint32_t senderId, const std::uint32_t receiverId) {
  Bytes packet(loginPacketSize);
  putLe32(packet, 0, static_cast<std::uint32_t>(loginPacketSize));
  putLe16(packet, 6, sequence);
  putLe32(packet, 8, senderId);
  putLe32(packet, 12, receiverId);
  putBe32(packet, 16,
          static_cast<std::uint32_t>(loginPacketSize - controlPacketSize));
  packet[20] = 1;
  putBe16(packet, 22, innerSequence);
  putLe16(packet, 26, tokenRequest);
  const auto user = obfuscateCredential(username);
  const auto pass = obfuscateCredential(password);
  putFixed(packet, 64, 16, user);
  putFixed(packet, 80, 16, pass);
  putText(packet, 96, 16, clientName);
  return packet;
}

Bytes NetworkPacketCodec::receiveStreamRequest(
    const std::string_view username, const std::string_view deviceName,
    const std::span<const std::uint8_t> identity,
    const std::uint16_t sequence, const std::uint16_t innerSequence,
    const std::uint16_t tokenRequest, const std::uint32_t token,
    const std::uint16_t civLocalPort, const std::uint16_t audioLocalPort,
    const std::uint32_t senderId, const std::uint32_t receiverId) {
  if (identity.size() != 16) return {};
  Bytes packet(streamRequestPacketSize);
  putLe32(packet, 0, static_cast<std::uint32_t>(streamRequestPacketSize));
  putLe16(packet, 6, sequence);
  putLe32(packet, 8, senderId);
  putLe32(packet, 12, receiverId);
  putBe32(packet, 16, static_cast<std::uint32_t>(
                          streamRequestPacketSize - controlPacketSize));
  packet[20] = 1;
  packet[21] = 3;
  putBe16(packet, 22, innerSequence);
  putLe16(packet, 26, tokenRequest);
  putLe32(packet, 28, token);
  putFixed(packet, 32, 16, identity);
  putText(packet, 64, 32, deviceName);
  const auto user = obfuscateCredential(username);
  putFixed(packet, 96, 16, user);
  packet[112] = 1;
  packet[113] = 0;  // Receive-only: never negotiate a transmit stream.
  packet[114] = lpcm16Codec;
  packet[115] = 0;
  putBe32(packet, 116, 12'000);
  putBe32(packet, 120, 0);
  putBe32(packet, 124, civLocalPort);
  putBe32(packet, 128, audioLocalPort);
  putBe32(packet, 132, 0);
  packet[136] = 1;
  return packet;
}

Bytes NetworkPacketCodec::transmitStreamRequest(
    const std::string_view username, const std::string_view deviceName,
    const std::span<const std::uint8_t> identity, const std::uint16_t sequence,
    const std::uint16_t innerSequence, const std::uint16_t tokenRequest,
    const std::uint32_t token, const std::uint16_t civLocalPort,
    const std::uint16_t audioLocalPort, const std::uint32_t senderId,
    const std::uint32_t receiverId) {
  auto packet = receiveStreamRequest(username, deviceName, identity, sequence,
      innerSequence, tokenRequest, token, civLocalPort, audioLocalPort, senderId, receiverId);
  if (packet.empty()) return {};
  packet[113] = 1;
  packet[115] = lpcm16Codec;
  putBe32(packet, 120, 12'000);
  putBe32(packet, 132, transmitBufferMilliseconds);
  return packet;
}

std::uint16_t NetworkPacketCodec::littleEndian16(
    const std::span<const std::uint8_t> packet, const std::size_t offset) {
  if (offset + 2 > packet.size()) return 0;
  return packet[offset] | (static_cast<std::uint16_t>(packet[offset + 1]) << 8U);
}
std::uint32_t NetworkPacketCodec::littleEndian32(
    const std::span<const std::uint8_t> packet, const std::size_t offset) {
  if (offset + 4 > packet.size()) return 0;
  return packet[offset] | (static_cast<std::uint32_t>(packet[offset + 1]) << 8U) |
      (static_cast<std::uint32_t>(packet[offset + 2]) << 16U) |
      (static_cast<std::uint32_t>(packet[offset + 3]) << 24U);
}
std::uint16_t NetworkPacketCodec::bigEndian16(
    const std::span<const std::uint8_t> packet, const std::size_t offset) {
  if (offset + 2 > packet.size()) return 0;
  return (static_cast<std::uint16_t>(packet[offset]) << 8U) | packet[offset + 1];
}

}  // namespace shdigi::icom
