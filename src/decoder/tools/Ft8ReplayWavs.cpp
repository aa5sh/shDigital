// SPDX-License-Identifier: GPL-3.0-or-later
// Replays saved FT8 periods (WSJT-X "Save all" files named yyMMdd_hhmmss.wav,
// 12 kHz 16-bit mono) through the app's decoder in time order, with the
// previous-period ("a7") history the live app keeps.
//
//   shdigi_ft8_replay [--ft4|--ft2] [--no-a7] [--ap-cq] [--ap-call CALL] FILE.wav...
//
// --ft4 replays FT4 periods (7.5 s; a7 looks two periods back, 15 s),
// --ft2 FT2 periods (3.75 s).
// --ap-call adds the app's whole-band "calls to CALL" hypothesis.
//
// Prints one line per decode: period, SNR, DT, base Hz, message, and "a7"
// for previous-period decodes.

#include "shdigi/decoder/NativeDecoder.hpp"
#include "shdigi/decoder/PreviousPeriodDecodes.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::vector<float> readWav(const std::string& path, std::size_t windowSamples) {
  std::ifstream file(path, std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(file)), {});
  std::vector<float> samples;
  // Find the "data" chunk; WSJT-X writes extra chunks before it.
  for (std::size_t offset = 12; offset + 8 <= bytes.size();) {
    std::uint32_t size = 0;
    std::memcpy(&size, bytes.data() + offset + 4, 4);
    if (std::memcmp(bytes.data() + offset, "data", 4) == 0) {
      const auto count = std::min<std::size_t>(size, bytes.size() - offset - 8) / 2;
      samples.resize(count);
      for (std::size_t index = 0; index < count; ++index) {
        std::int16_t value = 0;
        std::memcpy(&value, bytes.data() + offset + 8 + index * 2, 2);
        samples[index] = static_cast<float>(value);
      }
      break;
    }
    offset += 8 + size + (size & 1U);
  }
  samples.resize(windowSamples, 0.0F);
  return samples;
}

// Seconds since 2000 from "yyMMdd_hhmmss"; only differences matter.
std::int64_t slotNanoseconds(const std::string& stem) {
  int yy = 0, mo = 0, dd = 0, hh = 0, mi = 0, ss = 0;
  if (std::sscanf(stem.c_str(), "%2d%2d%2d_%2d%2d%2d", &yy, &mo, &dd, &hh, &mi, &ss) != 6)
    return 0;
  const std::int64_t days = yy * 372LL + mo * 31LL + dd;  // monotonic, not calendar
  return ((days * 24 + hh) * 3600LL + mi * 60LL + ss) * 1'000'000'000LL;
}

}  // namespace

int main(int argc, char** argv) {
  bool a7 = true;
  bool cq = false;
  auto mode = shdigi::DigitalMode::ft8;
  std::string apCall;
  std::vector<std::string> files;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--no-a7") == 0) a7 = false;
    else if (std::strcmp(argv[index], "--ap-cq") == 0) cq = true;
    else if (std::strcmp(argv[index], "--ft4") == 0) mode = shdigi::DigitalMode::ft4;
    else if (std::strcmp(argv[index], "--ft2") == 0) mode = shdigi::DigitalMode::ft2;
    else if (std::strcmp(argv[index], "--ap-call") == 0 && index + 1 < argc) apCall = argv[++index];
    else files.emplace_back(argv[index]);
  }
  if (files.empty()) {
    std::fprintf(stderr,
                 "usage: shdigi_ft8_replay [--ft4|--ft2] [--no-a7] [--ap-cq] [--ap-call CALL] "
                 "FILE.wav...\n");
    return 2;
  }
  std::sort(files.begin(), files.end(), [](const auto& left, const auto& right) {
    return std::filesystem::path(left).stem() < std::filesystem::path(right).stem();
  });
  const shdigi::NativeDecoder decoder;
  shdigi::PreviousPeriodDecodes history;
  for (const auto& path : files) {
    const auto stem = std::filesystem::path(path).stem().string();
    shdigi::DecodeRequest request{.receiver = "main",
                                  .windowSequence = 0,
                                  .slotStartEpochNanoseconds = slotNanoseconds(stem),
                                  .mode = mode,
                                  .samples = readWav(path, mode == shdigi::DigitalMode::ft4
                                                               ? 90'000
                                                           : mode == shdigi::DigitalMode::ft2
                                                               ? 45'000
                                                               : 180'000)};
    if (cq)
      request.apHypotheses.push_back(shdigi::makeApHypothesis(
          shdigi::ftx::encodeMessage(mode, "CQ K1ABC FN42").payload, shdigi::ApFields::call1));
    if (!apCall.empty())
      request.apHypotheses.push_back(shdigi::makeApHypothesis(
          shdigi::ftx::encodeMessage(mode, apCall + " K1ABC RRR").payload,
          shdigi::ApFields::call1));
    if (a7)
      request.previousPeriod = history.stationsBefore(request.receiver, request.mode,
                                                      request.slotStartEpochNanoseconds);
    const auto batch = decoder.decode(request);
    history.record(batch);
    for (const auto& message : batch.messages)
      std::printf("%s\t%.0f\t%.2f\t%.1f\t%s%s\n", stem.c_str(), message.estimatedSnrDb,
                  message.deltaTimeSeconds, message.baseFrequencyHz, message.text.c_str(),
                  message.previousPeriodDecoded() ? "\ta7"
                  : message.apDecoded()           ? "\tap"
                                                  : "");
  }
  return 0;
}
