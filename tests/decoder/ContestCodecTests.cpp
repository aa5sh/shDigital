// SPDX-License-Identifier: GPL-3.0-or-later
// Contest messages (directed CQ, ARRL Field Day, RTTY Roundup) encoded by
// shdigi_ftx must unpack to the same text in the decoder.
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "ShDigiDecoderCore.h"
#include "shdigi/ftx/MessageEncoder.hpp"

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
  if (ok) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

// The decoder unpacks the 91 bits a codeword carries: payload and CRC-14.
std::vector<std::uint8_t> withCrc(std::vector<std::uint8_t> bits) {
  std::uint16_t value = 0;
  auto push = [&value](std::uint8_t bit) {
    const auto top = static_cast<std::uint16_t>(value >> 13);
    value = static_cast<std::uint16_t>(((value & 0x1fffU) << 1) | bit);
    if (top) value ^= 0x2757U;
  };
  for (const auto bit : bits) push(bit);
  for (int index = 0; index < 19; ++index) push(0);
  for (int shift = 13; shift >= 0; --shift) bits.push_back(static_cast<std::uint8_t>((value >> shift) & 1U));
  return bits;
}

void roundTrip(const std::string& text, int type, int subtype = -1) {
  for (const auto mode : {shdigi::DigitalMode::ft8, shdigi::DigitalMode::ft4}) {
    const auto encoded = shdigi::ftx::encodeMessage(mode, text);
    check(encoded.succeeded() && encoded.payload.size() == 77, text + ": encodes (" + encoded.error + ")");
    if (!encoded.succeeded()) return;
    ShDigiDecodedMessage raw{};
    raw.struct_size = sizeof(raw);
    // Payload bits are before FT4 whitening; unpack them as FT8.
    const auto bits = withCrc(encoded.payload);
    const auto status = shdigi_decoder_unpack_message(SHDIGI_DECODER_MODE_FT8, bits.data(), bits.size(), &raw);
    check(status == 0, text + ": unpacks");
    check(std::string(raw.text) == text, text + ": round trip gave '" + raw.text + "'");
    check(static_cast<int>(raw.message_type) == type, text + ": message type");
    if (subtype >= 0) check(static_cast<int>(raw.subtype) == subtype, text + ": subtype");
  }
}

void rejects(const std::string& text) {
  check(!shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, text).succeeded(), text + ": rejected");
}
}  // namespace

int main() {
  // Directed CQ.
  roundTrip("CQ FD K1ABC FN42", 1);
  roundTrip("CQ RU W9XYZ EN52", 1);
  roundTrip("CQ DX AA5SH EM13", 1);
  roundTrip("CQ POTA AA5SH EM13", 1);
  roundTrip("CQ 145 AA5SH EM13", 1);
  // Field Day.
  roundTrip("K1ABC W9XYZ 6A WI", 0, 3);
  roundTrip("W9XYZ K1ABC R 2B EMA", 0, 3);
  roundTrip("K1ABC AA5SH 1D STX", 0, 3);
  roundTrip("K1ABC W9XYZ 16F DX", 0, 3);
  roundTrip("K1ABC W9XYZ 17A ONE", 0, 4);
  roundTrip("K1ABC W9XYZ R 32E WWA", 0, 4);
  // RTTY Roundup.
  roundTrip("K1ABC W9XYZ 579 WI", 3);
  roundTrip("W9XYZ K1ABC R 589 MA", 3);
  roundTrip("TU; KA1ABC K1ABC 599 TX", 3);
  roundTrip("K1ABC DL1ABC 559 0013", 3);
  roundTrip("K1ABC W9XYZ 529 PEI", 3);
  // Ordinary messages still pack as before.
  roundTrip("CQ AA5SH EM13", 1);
  roundTrip("K1ABC AA5SH R EM13", 1);
  roundTrip("K1ABC AA5SH R-07", 1);
  // Invalid contest fields.
  rejects("K1ABC W9XYZ 6G WI");
  rejects("K1ABC W9XYZ 33A WI");
  rejects("K1ABC W9XYZ 6A XX");
  rejects("K1ABC W9XYZ 519 WI");
  rejects("K1ABC W9XYZ 579 ZZ");
  rejects("CQ ABCDE K1ABC FN42");
  if (failures) return EXIT_FAILURE;
  std::cout << "contest codec ok\n";
  return EXIT_SUCCESS;
}
