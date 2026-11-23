// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/ftx/WaveformGenerator.hpp"

#include "ShDigiDecoderCore.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

namespace {
void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

std::vector<std::uint8_t> tones(const std::string_view text) {
  std::vector<std::uint8_t> result;
  result.reserve(text.size());
  for (const char value : text)
    result.push_back(static_cast<std::uint8_t>(value - '0'));
  return result;
}

void verifyFt8() {
  const auto expected = tones(
      "3140652000000001061111312405074033123140652413557007061626354075614100343140652");
  auto waveform = shdigi::ftx::generateWaveform(
      shdigi::DigitalMode::ft8, expected, 1500.0, 0.5);
  require(waveform.samples.size() == 151'680,
          "FT8 waveform must contain exactly 79 symbols");
  waveform.samples.resize(180'000, 0.0F);
  ShDigiDecoderConfig config{};
  require(shdigi_decoder_default_config(SHDIGI_DECODER_MODE_FT8, &config) ==
              SHDIGI_DECODER_OK,
          "FT8 extraction configuration must initialize");
  std::vector<std::uint8_t> recovered(79);
  std::vector<float> confidence(79);
  std::uint32_t written = 0;
  require(shdigi_decoder_extract_tones_f32(
              waveform.samples.data(), waveform.samples.size(), &config,
              1500.0F, recovered.data(), confidence.data(), recovered.size(),
              &written) == SHDIGI_DECODER_OK,
          "native receiver must extract generated FT8 tones");
  require(written == expected.size() && recovered == expected,
          "FT8 transmit/receive round trip must preserve every tone");
}

void verifyFt4() {
  const auto expected = tones(
      "0132103311233031311303032000111311023121300003120223200311103323222310023323032230132311232333121303201");
  const auto waveform = shdigi::ftx::generateWaveform(
      shdigi::DigitalMode::ft4, expected, 1500.0, 0.5);
  require(waveform.samples.size() == 60'480,
          "FT4 waveform must include both ramp symbols");
  ShDigiDecoderConfig config{};
  require(shdigi_decoder_default_config(SHDIGI_DECODER_MODE_FT4, &config) ==
              SHDIGI_DECODER_OK,
          "FT4 extraction configuration must initialize");
  std::vector<std::uint8_t> recovered(105);
  std::vector<float> confidence(105);
  std::uint32_t written = 0;
  require(shdigi_decoder_extract_tones_f32(
              waveform.samples.data(), waveform.samples.size(), &config,
              1500.0F, recovered.data(), confidence.data(), recovered.size(),
              &written) == SHDIGI_DECODER_OK,
          "native receiver must extract generated FT4 tones");
  require(written == 105 &&
              std::equal(expected.begin(), expected.end(), recovered.begin() + 1),
          "FT4 transmit/receive round trip must preserve all 103 payload tones");
}
}  // namespace

int main() {
  verifyFt8();
  verifyFt4();
  require(shdigi::ftx::generateWaveform(
              shdigi::DigitalMode::ft8, {}, 1500.0, 0.5).samples.empty(),
          "invalid tone counts must fail closed");
  require(shdigi::ftx::generateWaveform(
              shdigi::DigitalMode::ft4, std::vector<std::uint8_t>(103),
              1500.0, 1.0).samples.empty(),
          "unsafe amplitude must fail closed");
  std::cout << "shdigi_ftx_waveform_tests: PASS\n";
  return EXIT_SUCCESS;
}
