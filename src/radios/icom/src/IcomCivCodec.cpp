// SPDX-License-Identifier: Apache-2.0
#include "shdigi/radios/icom/IcomCivCodec.hpp"

#include <algorithm>
#include <array>

namespace shdigi::icom {

void CivCodec::append(const std::span<const std::uint8_t> bytes) {
  buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

std::optional<CivFrame> CivCodec::takeFrame() {
  const std::array<std::uint8_t, 2> preamble{0xfe, 0xfe};
  const auto start = std::search(buffer_.begin(), buffer_.end(),
                                 preamble.begin(), preamble.end());
  if (start == buffer_.end()) {
    if (buffer_.size() > 1) buffer_.erase(buffer_.begin(), buffer_.end() - 1);
    return std::nullopt;
  }
  if (start != buffer_.begin()) buffer_.erase(buffer_.begin(), start);
  if (buffer_.size() < 6) return std::nullopt;
  const auto end = std::find(buffer_.begin() + 4, buffer_.end(), 0xfd);
  if (end == buffer_.end()) return std::nullopt;
  CivFrame frame{.destination = buffer_[2],
                 .source = buffer_[3],
                 .command = buffer_[4],
                 .data = Bytes(buffer_.begin() + 5, end)};
  buffer_.erase(buffer_.begin(), end + 1);
  return frame;
}

void CivCodec::reset() { buffer_.clear(); }

Bytes CivCodec::buildFrame(const std::uint8_t destination,
                           const std::uint8_t command,
                           const std::span<const std::uint8_t> data) {
  Bytes result{0xfe, 0xfe, destination, controllerAddress, command};
  result.insert(result.end(), data.begin(), data.end());
  result.push_back(0xfd);
  return result;
}

Bytes CivCodec::frequencyQuery(const std::uint8_t destination) {
  return buildFrame(destination, 0x03);
}
Bytes CivCodec::modeQuery(const std::uint8_t destination) {
  return buildFrame(destination, 0x04);
}
Bytes CivCodec::dataModeQuery(const std::uint8_t destination) {
  const std::array<std::uint8_t, 1> data{0x06};
  return buildFrame(destination, 0x1a, data);
}
Bytes CivCodec::meterQuery(const std::uint8_t destination,
                           const std::uint8_t selector) {
  const std::array<std::uint8_t, 1> data{selector};
  return buildFrame(destination, 0x15, data);
}

Bytes CivCodec::encodeFrequency(std::uint64_t frequencyHz,
                                const std::size_t byteCount) {
  if (byteCount == 0 || byteCount > 6) return {};
  Bytes result;
  result.reserve(byteCount);
  for (std::size_t index = 0; index < byteCount; ++index) {
    const auto low = frequencyHz % 10;
    frequencyHz /= 10;
    const auto high = frequencyHz % 10;
    frequencyHz /= 10;
    result.push_back(static_cast<std::uint8_t>(low | (high << 4U)));
  }
  return frequencyHz == 0 ? result : Bytes{};
}

std::optional<std::uint64_t> CivCodec::decodeFrequency(
    const std::span<const std::uint8_t> data) {
  if (data.empty() || data.size() > 6) return std::nullopt;
  std::uint64_t value = 0;
  std::uint64_t place = 1;
  for (const auto byte : data) {
    const auto low = byte & 0x0fU;
    const auto high = (byte >> 4U) & 0x0fU;
    if (low > 9 || high > 9) return std::nullopt;
    value += low * place;
    place *= 10;
    value += high * place;
    place *= 10;
  }
  return value;
}

std::optional<int> CivCodec::decodeMeterValue(
    const std::span<const std::uint8_t> data) {
  if (data.size() != 2 || (data[0] & 0xf0U) != 0) return std::nullopt;
  const int value = (data[0] & 0x0fU) * 100 +
      ((data[1] >> 4U) & 0x0fU) * 10 + (data[1] & 0x0fU);
  if ((data[0] & 0x0fU) > 2 || ((data[1] >> 4U) & 0x0fU) > 9 ||
      (data[1] & 0x0fU) > 9 || value > 255)
    return std::nullopt;
  return value;
}

}  // namespace shdigi::icom
