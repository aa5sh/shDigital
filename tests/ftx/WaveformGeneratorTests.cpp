// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/ftx/WaveformGenerator.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/decoder/NativeDecoder.hpp"
#include "shdigi/core/HoundProtocol.hpp"

#include "ShDigiDecoderCore.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>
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

// FT2 is FT4 at 288 samples per symbol. Encode two messages, place them in a
// 3.75 s window with the 0.3 s transmit lead (one 40 ms late), add noise,
// and decode the window.
void verifyFt2() {
  const auto first = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft2, "CQ AA5SH EM12");
  const auto second = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft2, "K1ABC AA5SH -07");
  require(first.error.empty() && first.tones.size() == 103 && second.tones.size() == 103,
          "FT2 messages must encode to 103 tones");
  const auto a = shdigi::ftx::generateWaveform(shdigi::DigitalMode::ft2, first.tones, 1000.0, 0.4);
  const auto b = shdigi::ftx::generateWaveform(shdigi::DigitalMode::ft2, second.tones, 1812.5, 0.4);
  require(a.mode == shdigi::DigitalMode::ft2 && a.samples.size() == 30'240,
          "FT2 waveform must be 105 symbols of 288 samples (2.52 s)");
  std::vector<float> window(45'000, 0.0F);
  std::mt19937 random(7);
  std::normal_distribution<float> noise(0.0F, 0.25F);
  for (auto& sample : window) sample = noise(random);
  for (std::size_t i = 0; i < a.samples.size(); ++i) window[3'600 + i] += a.samples[i];
  for (std::size_t i = 0; i < b.samples.size(); ++i) window[4'080 + i] += b.samples[i];
  const shdigi::NativeDecoder decoder;
  const auto batch = decoder.decode({.receiver = "main", .mode = shdigi::DigitalMode::ft2,
                                     .samples = window});
  require(batch.succeeded(), "FT2 window must decode without error");
  const auto found = [&](const std::string_view text, const float hz) {
    return std::ranges::any_of(batch.messages, [&](const auto& message) {
      return message.text == text && std::abs(message.frequencyHz - hz) < 10.0F;
    });
  };
  // Decodes report the centre frequency, 1.5 tones (62.5 Hz) above the base,
  // and DT relative to FT2's 0.3 s transmit lead, so an on-time signal reads
  // 0.0 s (the second starts 40 ms late).
  constexpr float centre = 1.5F * 12000.0F / 288.0F;
  require(found("CQ AA5SH EM12", 1000.0F + centre), "FT2 CQ must decode at its frequency");
  require(found("K1ABC AA5SH -07", 1812.5F + centre), "FT2 report must decode at its frequency");
  require(std::ranges::all_of(batch.messages, [](const auto& message) {
            return std::abs(message.deltaTimeSeconds) < 0.05F ||
                   std::abs(message.deltaTimeSeconds - 0.04F) < 0.05F;
          }), "FT2 DT must reflect each signal's start");
  // The same audio is not FT4: the symbol rate differs.
  const auto ft4 = decoder.decode({.receiver = "main", .mode = shdigi::DigitalMode::ft4,
                                   .samples = std::vector<float>(window.begin(), window.end())});
  require(ft4.messages.empty(), "FT2 audio must not decode as FT4");
}

// A strong signal's weak image elsewhere in the passband (same message, same
// DT) is reported once, at the strong signal's frequency.
void verifyRepeatsCollapse() {
  const auto cq = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, "CQ TG9AUO EK44");
  const auto other = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, "W4JHV KB2OBF -18");
  require(cq.tones.size() == 79 && other.tones.size() == 79, "FT8 messages must encode");
  const auto strong = shdigi::ftx::generateWaveform(shdigi::DigitalMode::ft8, cq.tones, 1856.0, 0.5);
  const auto image = shdigi::ftx::generateWaveform(shdigi::DigitalMode::ft8, cq.tones, 1663.0, 0.08);
  const auto third = shdigi::ftx::generateWaveform(shdigi::DigitalMode::ft8, other.tones, 700.0, 0.3);
  std::vector<float> window(180'000, 0.0F);
  std::mt19937 random(11);
  std::normal_distribution<float> noise(0.0F, 0.05F);
  for (auto& sample : window) sample = noise(random);
  for (std::size_t i = 0; i < strong.samples.size(); ++i)
    window[6'000 + i] += strong.samples[i] + image.samples[i] + third.samples[i];
  const shdigi::NativeDecoder decoder;
  const auto batch = decoder.decode({.receiver = "main", .mode = shdigi::DigitalMode::ft8,
                                     .samples = window});
  require(batch.succeeded(), "FT8 window must decode");
  const auto copies = std::ranges::count_if(batch.messages, [](const auto& message) {
    return message.text == "CQ TG9AUO EK44";
  });
  require(copies == 1, "a message must be reported once per window");
  const auto kept = std::ranges::find_if(batch.messages, [](const auto& message) {
    return message.text == "CQ TG9AUO EK44";
  });
  require(std::abs(kept->baseFrequencyHz - 1856.0F) < 7.0F, "the strongest copy must be kept");
  require(std::ranges::any_of(batch.messages, [](const auto& message) {
            return message.text == "W4JHV KB2OBF -18";
          }), "other messages must still decode");
}

// Compound calls: hashed in standard messages, in full in type 4 ones; the
// native decoder recovers the text, with hashes for <...>.
void verifyCompoundCalls() {
  require(!shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, "HC1MD/2 AA5SH -01").succeeded(),
          "a compound call must not be shortened into a standard message");
  const auto decode = [](const std::string_view text) {
    const auto encoded = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, text);
    require(encoded.succeeded(), "compound-call message must encode");
    auto waveform = shdigi::ftx::generateWaveform(shdigi::DigitalMode::ft8, encoded.tones, 1200.0, 0.5);
    std::vector<float> window(180'000, 0.0F);
    for (std::size_t i = 0; i < waveform.samples.size(); ++i) window[6'000 + i] = waveform.samples[i];
    const shdigi::NativeDecoder decoder;
    const auto batch = decoder.decode({.receiver = "main", .mode = shdigi::DigitalMode::ft8,
                                       .samples = window});
    require(batch.messages.size() == 1, "compound-call message must decode once");
    return batch.messages.front();
  };
  const auto report = decode("<HC1MD/2> AA5SH -01");
  require(report.text == "<...> AA5SH -01" && report.messageType == 1 &&
              report.hash1 == shdigi::ft8CallHash("HC1MD/2", 22),
          "a hashed call must carry its 22-bit hash");
  const auto rr73 = decode("HC1MD/2 <AA5SH> RR73");
  require(rr73.text == "HC1MD/2 <...> RR73" && rr73.messageType == 4 &&
              rr73.hash2 == shdigi::ft8CallHash("AA5SH", 12),
          "a type 4 message must carry the full call and a 12-bit hash");
  const auto signoff = decode("<K1ABC> KH6/AA5SH 73");
  require(signoff.text == "<...> KH6/AA5SH 73" && signoff.hash1 == shdigi::ft8CallHash("K1ABC", 12),
          "type 4 must also carry the hash first");
  require(decode("CQ HC1MD/2").text == "CQ HC1MD/2", "a compound CQ must round-trip");
}
}  // namespace

int main() {
  verifyCompoundCalls();
  verifyRepeatsCollapse();
  verifyFt2();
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
