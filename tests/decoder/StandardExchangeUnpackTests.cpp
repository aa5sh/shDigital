// SPDX-License-Identifier: GPL-3.0-or-later
// Exchange values of standard (i3 = 1) FT8 messages, unpacked as WSJT-X's
// unpk77 does (lib/77bit/packjt77.f90).
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "ShDigiDecoderCore.h"
#include "shdigi/ftx/MessageEncoder.hpp"

namespace {
void require(const bool ok, const std::string& message) {
  if (ok) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

// The 91 bits unpack takes: the payload and its CRC-14, found by trying
// each value against the core's own CRC check.
std::vector<std::uint8_t> withCrc(std::vector<std::uint8_t> payload) {
  payload.resize(91);
  for (unsigned crc = 0; crc < (1U << 14); ++crc) {
    for (int bit = 0; bit < 14; ++bit) payload[77 + bit] = (crc >> (13 - bit)) & 1U;
    if (shdigi_decoder_validate_crc14(payload.data(), payload.size()) == SHDIGI_DECODER_OK)
      return payload;
  }
  require(false, "find the CRC");
  return payload;
}

// "K1ABC W9XYZ" with the 15-bit exchange field set to value.
std::string unpackWithExchange(const unsigned value) {
  auto payload = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, "K1ABC W9XYZ RRR").payload;
  require(payload.size() == 77, "encode the base message");
  for (int bit = 0; bit < 15; ++bit) payload[59 + bit] = (value >> (14 - bit)) & 1U;
  payload = withCrc(payload);
  ShDigiDecodedMessage message{};
  message.struct_size = sizeof(message);
  const auto status = shdigi_decoder_unpack_message(SHDIGI_DECODER_MODE_FT8, payload.data(),
                                                    payload.size(), &message);
  if (status != SHDIGI_DECODER_OK) return "(rejected)";
  return message.text;
}
}  // namespace

int main() {
  // WSJT-X sends RR73 as the grid square (32373); other programs send
  // irpt 3 (32403), which WSJT-X also reads as RR73.
  require(unpackWithExchange(32373) == "K1ABC W9XYZ RR73", "grid-square RR73");
  require(unpackWithExchange(32403) == "K1ABC W9XYZ RR73", "irpt 3 RR73");
  require(unpackWithExchange(32401) == "K1ABC W9XYZ", "irpt 1: calls only");
  require(unpackWithExchange(32402) == "K1ABC W9XYZ RRR", "RRR");
  require(unpackWithExchange(32404) == "K1ABC W9XYZ 73", "73");
  // Reports: irpt = isnr + 35, with -50..-31 sent as +51..+70.
  require(unpackWithExchange(32405) == "K1ABC W9XYZ -30", "report -30");
  require(unpackWithExchange(32484) == "K1ABC W9XYZ +49", "report +49");
  require(unpackWithExchange(32486) == "K1ABC W9XYZ -50", "report -50");
  require(unpackWithExchange(32505) == "K1ABC W9XYZ -31", "report -31");
  // Round trip through the encoder, whose -50..-31 wrap matches.
  for (const int snr : {-50, -35, -31, -30, 0, 49}) {
    char text[32];
    std::snprintf(text, sizeof(text), "K1ABC W9XYZ R%+03d", snr);
    const auto payload =
        withCrc(shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, text).payload);
    ShDigiDecodedMessage message{};
    message.struct_size = sizeof(message);
    require(shdigi_decoder_unpack_message(SHDIGI_DECODER_MODE_FT8, payload.data(), payload.size(),
                                          &message) == SHDIGI_DECODER_OK &&
                std::string(message.text) == text && message.report_db == snr,
            std::string("round trip ") + text);
  }
  return EXIT_SUCCESS;
}
