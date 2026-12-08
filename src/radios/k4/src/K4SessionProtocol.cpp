// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4SessionProtocol.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace shdigi::k4 {

bool SessionProtocol::validAuthenticationHash(const std::string_view hash) {
  return hash.size() == 96 && std::ranges::all_of(hash, [](unsigned char c) {
    return std::isdigit(c) || (c >= 'a' && c <= 'f');
  });
}

Bytes SessionProtocol::encodeCat(const std::string_view command) {
  if (command.empty() || command.back() != ';') return {};
  Bytes payload{0, 0, 0};
  payload.insert(payload.end(), command.begin(), command.end());
  return FrameCodec::encode(payload);
}

std::vector<std::string_view> SessionProtocol::startupCommands() {
  // RDY asks for a full state snapshot; the K4 streams PAN only after it.
  return {"RDY;", "K41;", "ER1;", "EM3;", "SL3;", "AI5;", "SM1;", "TM1;",
          "FA;", "FB;", "MD;", "MD$;", "FT;", "SM;", "SM$;",
          "TQX;", "PCX;", "TS;"};
}

std::optional<PayloadType> SessionProtocol::payloadType(
    const std::span<const std::uint8_t> payload) {
  if (payload.empty() || payload.front() > 3) return std::nullopt;
  return static_cast<PayloadType>(payload.front());
}

std::optional<RadioPanadapterFrame> SessionProtocol::decodePanadapter(
    const std::span<const std::uint8_t> payload) {
  constexpr std::size_t headerSize = 27;
  if (payload.size() < headerSize + 16 || payload[0] != 2 || payload[4] > 1)
    return std::nullopt;
  std::uint64_t raw = 0;
  for (int i = 7; i >= 0; --i) raw = (raw << 8) | payload[11 + i];
  const auto center = static_cast<std::int64_t>(raw);
  std::int32_t spanKhz = 0;
  for (int i = 3; i >= 0; --i)
    spanKhz = static_cast<std::int32_t>(
        (static_cast<std::uint32_t>(spanKhz) << 8) | payload[19 + i]);
  if (center < 100'000 || center > 1'000'000'000 || spanKhz < 1 ||
      spanKhz > 2000)
    return std::nullopt;
  const auto halfSpan = static_cast<std::int64_t>(spanKhz) * 500;
  if (center <= halfSpan) return std::nullopt;
  RadioPanadapterFrame frame;
  frame.main = payload[4] == 0;
  frame.lowHz = static_cast<std::uint64_t>(center - halfSpan);
  frame.highHz = static_cast<std::uint64_t>(center + halfSpan);
  frame.levelsDb.reserve(payload.size() - headerSize);
  for (auto i = headerSize; i < payload.size(); ++i)
    frame.levelsDb.push_back(static_cast<float>(payload[i]) - 162.0F);
  return frame;
}

}  // namespace shdigi::k4
