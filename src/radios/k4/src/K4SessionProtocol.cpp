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
  return {"K41;", "ER1;", "EM3;", "SL3;", "AI5;", "SM1;", "TM1;",
          "FA;", "FB;", "MD;", "MD$;", "FT;", "SM;", "SM$;",
          "TQX;", "PCX;", "TS;"};
}

std::optional<PayloadType> SessionProtocol::payloadType(
    const std::span<const std::uint8_t> payload) {
  if (payload.empty() || payload.front() > 3) return std::nullopt;
  return static_cast<PayloadType>(payload.front());
}

}  // namespace shdigi::k4
