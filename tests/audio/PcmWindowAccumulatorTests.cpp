// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/audio/PcmWindowAccumulator.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

namespace {
void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}
}  // namespace

int main() {
  constexpr std::int64_t second = 1'000'000'000;
  std::vector<float> ft8Samples(162'000, 0.25F);
  shdigi::PcmWindowAccumulator main("main", shdigi::DigitalMode::ft8);
  auto ft8 = main.ingest({.receiver = "main",
                          .sampleRate = 12'000,
                          .firstSampleEpochNanoseconds = 300 * second,
                          .samples = ft8Samples});
  require(ft8.completedWindow.has_value(), "FT8 should emit at 13.5 seconds");
  require(ft8.completedWindow->samples.size() == 180'000,
          "FT8 output must be a padded 15-second window");
  require(ft8.completedWindow->capturedSamples == 162'000,
          "FT8 captured count must be retained");
  require(ft8.completedWindow->receiver == "main",
          "FT8 receiver identity must be retained");

  std::vector<float> ft4Samples(72'000, -0.5F);
  shdigi::PcmWindowAccumulator sub("sub", shdigi::DigitalMode::ft4);
  auto ft4 = sub.ingest({.receiver = "sub",
                         .sampleRate = 12'000,
                         .firstSampleEpochNanoseconds = 300 * second,
                         .samples = ft4Samples});
  require(ft4.completedWindow.has_value(), "FT4 should emit at 6 seconds");
  require(ft4.completedWindow->samples.size() == 90'000,
          "FT4 output must be a padded 7.5-second window");
  require(ft4.completedWindow->mode == shdigi::DigitalMode::ft4,
          "Sub receiver may use a mode independent from Main");

  // FT4 boundaries alternate integer and half seconds; never round to seconds.
  for (int slot = 0; slot < 8; ++slot) {
    shdigi::PcmWindowAccumulator halfSecond("sub", shdigi::DigitalMode::ft4);
    const auto start = 300 * second + slot * 7'500'000'000LL;
    auto window = halfSecond.ingest({.receiver = "sub",
                                    .firstSampleEpochNanoseconds = start,
                                    .samples = ft4Samples});
    require(window.completedWindow && window.completedWindow->slotStartEpochNanoseconds == start,
            "FT4 must retain exact half-second UTC slot starts across a minute");
  }

  shdigi::PcmWindowAccumulator interrupted("main");
  std::vector<float> shortFrame(1'200, 0.1F);
  auto first = interrupted.ingest({.receiver = "main",
                                   .firstSampleEpochNanoseconds = 600 * second,
                                   .samples = shortFrame});
  require(!first.discontinuity, "first frame is not a discontinuity");
  auto gap = interrupted.ingest({.receiver = "main",
                                 .firstSampleEpochNanoseconds =
                                     601 * second,
                                 .samples = shortFrame});
  require(gap.discontinuity, "an audio-clock gap must be reported");
  require(!gap.completedWindow, "a partial discontinuous slot must not decode");

  auto wrongReceiver = main.ingest({.receiver = "sub",
                                    .firstSampleEpochNanoseconds = 700 * second,
                                    .samples = shortFrame});
  require(wrongReceiver.rejected, "receiver cross-wiring must be rejected");

  std::cout << "shdigi_audio_tests: PASS\n";
  return EXIT_SUCCESS;
}
