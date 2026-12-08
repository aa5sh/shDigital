// SPDX-License-Identifier: GPL-3.0-or-later
// Measures a priori (AP) decoding: extra weak-signal decodes over normal
// decoding, and false decodes on noise. Not a ctest; run by hand when the AP
// thresholds change:
//   shdigi_ap_calibration [trials] [ft8|ft4] [first SNR] [steps] [noise windows] [full] [sent message]
#include "shdigi/decoder/NativeDecoder.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/ftx/WaveformGenerator.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>

namespace {
std::vector<float> window(shdigi::DigitalMode mode, const std::vector<float>* signal,
                          double snrDb, unsigned seed) {
  const std::size_t length = mode == shdigi::DigitalMode::ft8 ? 180'000 : 90'000;
  std::vector<float> samples(length);
  std::mt19937 random(seed);
  std::normal_distribution<float> noise(0.0F, 1.0F);
  for (auto& sample : samples) sample = noise(random);
  if (signal) {
    // SNR in 2500 Hz: (A^2/2) / (sigma^2 * 2500/6000) with sigma = 1.
    const double amplitude = std::sqrt(2.0 * std::pow(10.0, snrDb / 10.0) * 2500.0 / 6000.0);
    const std::size_t offset = 6'000;  // 0.5 s.
    for (std::size_t i = 0; i < signal->size() && offset + i < length; ++i)
      samples[offset + i] += static_cast<float>(amplitude * (*signal)[i]);
  }
  return samples;
}
}  // namespace

int main(int argc, char** argv) {
  const int trials = argc > 1 ? std::atoi(argv[1]) : 20;
  const auto mode = argc > 2 && std::string(argv[2]) == "ft4" ? shdigi::DigitalMode::ft4
                                                              : shdigi::DigitalMode::ft8;
  // "full": the partner's closing message, tried as whole-message hypotheses
  // within 50 Hz of the partner, as the app does.
  const bool full = argc > 6 && std::string(argv[6]) == "full";
  // An optional 7th argument sends another message, such as the partner
  // repeating a report while full-message hypotheses wait for RR73.
  const std::string text = argc > 7 ? argv[7] : full ? "AA5SH K1ABC RR73" : "AA5SH K1ABC R-12";
  const auto encoded = shdigi::ftx::encodeMessage(mode, text);
  const auto apTemplate = shdigi::ftx::encodeMessage(mode, "AA5SH K1ABC RRR");
  const auto myTemplate = shdigi::ftx::encodeMessage(mode, "AA5SH K9ZZZ RRR");
  if (!encoded.succeeded() || !apTemplate.succeeded()) return 1;
  // Unit amplitude (the generator caps at 0.95): the window builder scales it to the SNR.
  auto waveform = shdigi::ftx::generateWaveform(mode, encoded.tones, 1500.0, 0.5);
  for (auto& sample : waveform.samples) sample *= 2.0F;
  const float center = 1500.0F + (mode == shdigi::DigitalMode::ft8 ? 3.5F * 6.25F : 1.5F * 20.833F);
  std::vector<shdigi::ApHypothesis> hypotheses{
      shdigi::makeApHypothesis(apTemplate.payload, shdigi::ApFields::call1AndCall2,
                               center - 25.0F, center + 25.0F),
      shdigi::makeApHypothesis(myTemplate.payload, shdigi::ApFields::call1)};
  if (full) {
    hypotheses.clear();
    for (const char* ending : {"RRR", "RR73", "73"})
      hypotheses.push_back(shdigi::makeApHypothesis(
          shdigi::ftx::encodeMessage(mode, std::string("AA5SH K1ABC ") + ending).payload,
          shdigi::ApFields::fullMessage, center - 50.0F, center + 50.0F));
  }
  shdigi::NativeDecoder decoder;
  const auto decode = [&](const std::vector<float>& samples, bool ap, unsigned maxErrors) {
    shdigi::DecodeRequest request{.receiver = "main", .mode = mode, .samples = samples};
    if (ap) {
      request.apHypotheses = hypotheses;
      for (auto& hypothesis : request.apHypotheses) hypothesis.maximumHardErrors = maxErrors;
    }
    return decoder.decode(request);
  };
  std::printf("mode %s, %d trials per SNR\n", mode == shdigi::DigitalMode::ft8 ? "FT8" : "FT4", trials);
  const unsigned limit = std::getenv("AP_LIMIT") ? static_cast<unsigned>(std::atoi(std::getenv("AP_LIMIT"))) : 0U;
  std::map<unsigned, int> trueErrors, falseErrors;
  std::printf("%s hypotheses\n", full ? "full-message" : "call");
  const double start = argc > 3 ? std::atof(argv[3]) : (mode == shdigi::DigitalMode::ft8 ? -18.0 : -12.0);
  const double steps = argc > 4 ? std::atof(argv[4]) : 8.0;
  for (double snr = start; snr >= start - steps; snr -= 1.0) {
    int normal = 0, withAp = 0, apOnly = 0;
    for (int trial = 0; trial < trials; ++trial) {
      const auto samples = window(mode, &waveform.samples, snr, 1000U + static_cast<unsigned>(trial));
      const auto plain = decode(samples, false, 0);
      // Default limits, or AP_LIMIT (e.g. 174) to see how close wrong messages come.
      const auto assisted = decode(samples, true, limit);
      if (!plain.error.empty() || !assisted.error.empty())
        std::printf("decode error: %s / %s\n", plain.error.c_str(), assisted.error.c_str());
      if (std::getenv("AP_DEBUG"))
        for (const auto& message : plain.messages)
          std::printf("  plain: '%s' %.1f Hz\n", message.text.c_str(), message.frequencyHz);
      bool plainFound = false, apFound = false;
      for (const auto& message : plain.messages) plainFound |= message.text == text;
      for (const auto& message : assisted.messages) {
        if (message.text == text) {
          apFound = true;
          if (message.apDecoded()) ++trueErrors[message.correctedBits];
        } else if (message.apDecoded()) {
          ++falseErrors[message.correctedBits];
        }
      }
      normal += plainFound;
      withAp += apFound;
      apOnly += apFound && !plainFound;
    }
    std::printf("SNR %+5.1f dB: normal %3d/%d  with AP %3d/%d  (AP-only %d)\n",
                snr, normal, trials, withAp, trials, apOnly);
  }
  const int noiseWindows = argc > 5 ? std::atoi(argv[5]) : trials * 5;
  for (int trial = 0; trial < noiseWindows; ++trial) {
    const auto noise = decode(window(mode, nullptr, 0.0, 50'000U + static_cast<unsigned>(trial)), true, 174);
    for (const auto& message : noise.messages)
      if (message.apDecoded()) ++falseErrors[message.correctedBits];
  }
  std::printf("\nhard errors of true AP decodes:\n");
  for (const auto& [errors, count] : trueErrors) std::printf("  %3u: %d\n", errors, count);
  std::printf("hard errors of false AP decodes (signal windows at the default limit; %d noise-only windows without one):\n", noiseWindows);
  for (const auto& [errors, count] : falseErrors) std::printf("  %3u: %d\n", errors, count);
  return 0;
}
