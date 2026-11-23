// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cstdlib>
#include <iostream>

#include "ShDigiDecoderCore.h"
#include "shdigi/core/HoundProtocol.hpp"
#include "shdigi/decoder/NativeDecoder.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/ftx/WaveformGenerator.hpp"
using namespace shdigi;
void require(bool ok, const char* msg) {
  if (!ok) {
    std::cerr << msg << '\n';
    std::exit(1);
  }
}
int main() {
  // Existing official ft8code black-box output; provenance in
  // native/decoder/PROVENANCE.md milestone 9.
  constexpr auto bits =
      "000010011011110111100011010100001100001010010011101110"
      "0000110010010101100100011110011000000";
  std::vector<std::uint8_t> payload;
  for (const char c : std::string(bits)) payload.push_back(c - '0');
  ShDigiDecodedMessage raw{};
  raw.struct_size = sizeof(raw);
  require(shdigi_decoder_unpack_message(SHDIGI_DECODER_MODE_FT8, payload.data(),
                                        payload.size(), &raw) == 0,
          "official compound unpack");
  require(raw.message_type == 0 && raw.subtype == 1 && raw.hash2 == 201 &&
              raw.report_db == -8,
          "official compound fields");
  constexpr auto tones =
      "31406520322475235151332640211343171531406520274070727"
      "30041362310127254663140652";
  std::vector<std::uint8_t> symbols;
  for (const char c : std::string(tones)) symbols.push_back(c - '0');
  auto waveform = ftx::generateWaveform(DigitalMode::ft8, symbols, 400, 0.5);
  require(!waveform.samples.empty(),
          "construct deterministic Fox receive fixture");
  waveform.samples.insert(waveform.samples.begin(), 6000, 0.0f);
  waveform.samples.resize(180000);
  const auto batch =
      NativeDecoder{}.decode({.receiver = "fixture.main",
                              .windowSequence = 1,
                              .slotStartEpochNanoseconds = 1500000000000LL,
                              .samples = waveform.samples});
  const auto found = std::find_if(
      batch.messages.begin(), batch.messages.end(),
      [](const auto& m) { return m.messageType == 0 && m.subtype == 1; });
  require(batch.succeeded() && found != batch.messages.end(),
          "decode actual combined waveform through C++ pipeline");
  require(found->hash2 == 201 && found->call1 == "K1ABC" &&
              found->call2 == "W9XYZ" &&
              std::abs(found->baseFrequencyHz - 400) < 2,
          "wrapper preserves hashes, recipients and base frequency");
  HoundCallbook calls;
  calls.learn("KH1/KH7Z", 1500000000000LL);
  const auto parsed = parseHoundFoxMessage(
      {found->call1, found->call2, found->exchange, found->messageType,
       found->subtype, found->flags, found->hash1, found->hash2,
       found->reportDb, found->baseFrequencyHz, -12},
      calls, 1500000000000LL);
  require(parsed && parsed->fox == "KH1/KH7Z" && parsed->audioHz == 400,
          "structured conventional Fox receive");
  for (const auto* message : {"KH7Z K1ABC FN42", "KH7Z K1ABC R-12"}) {
    const auto encoded = ftx::encodeMessage(DigitalMode::ft8, message);
    require(encoded.succeeded(), "Hound outgoing messages encode");
    auto wave =
        ftx::generateWaveform(DigitalMode::ft8, encoded.tones, 400, 0.5);
    wave.samples.insert(wave.samples.begin(), 6000, 0.0f);
    wave.samples.resize(180000);
    const auto decoded = NativeDecoder{}.decode(
        {.receiver = "fixture.main", .samples = wave.samples});
    require(std::any_of(decoded.messages.begin(), decoded.messages.end(),
                        [&](const auto& m) { return m.text == message; }),
            "Hound outgoing waveform roundtrip");
  }
  require(
      !ftx::encodeMessage(DigitalMode::ft8, "K1ABC RR73; W9XYZ <KH1/KH7Z> -08")
           .succeeded(),
      "no Fox TX encoder exposed");
  std::cout << "Hound codec fixtures passed\n";
}
