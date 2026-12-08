// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace shdigi::ftx {

struct EncodedMessage {
  std::string normalizedMessage;
  std::vector<std::uint8_t> tones;
  // The 77 payload bits before FT4 whitening, CRC and parity.
  std::vector<std::uint8_t> payload;
  std::string error;

  [[nodiscard]] bool succeeded() const { return error.empty(); }
};

[[nodiscard]] EncodedMessage encodeMessage(DigitalMode mode,
                                           std::string_view message);

}  // namespace shdigi::ftx
