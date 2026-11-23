// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/rtty/RttyModulator.hpp"

#include "shdigi/rtty/Baudot.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace shdigi::rtty {
namespace {

std::vector<std::uint8_t> codesFor(const std::string_view prepared, const bool unshiftOnSpace) {
  std::vector<std::uint8_t> codes{kLetters};
  const auto text = encodeBaudot(prepared, unshiftOnSpace);
  codes.insert(codes.end(), text.begin(), text.end());
  return codes;
}

}  // namespace

std::string prepareRttyText(const std::string_view text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(text[i])));
    if (c == '\r' || c == '\n') {
      // One CR LF per line break, whatever the source used.
      if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
      out += "\r\n";
      continue;
    }
    if (c == '\t') { out += ' '; continue; }
    if (std::iscntrl(static_cast<unsigned char>(c))) continue;
    if (c == ' ' || !encodeBaudot(std::string_view(&c, 1)).empty()) out += c;
  }
  return out;
}

std::size_t rttyCodeCount(const std::string_view prepared, const bool unshiftOnSpace) {
  return codesFor(prepared, unshiftOnSpace).size();
}

double rttyTextSeconds(const std::string_view prepared, const double baud,
                       const double stopBits, const bool unshiftOnSpace) {
  if (baud <= 0) return 0.0;
  return static_cast<double>(rttyCodeCount(prepared, unshiftOnSpace)) * (6.0 + stopBits) / baud;
}

std::vector<float> rttyWaveform(const std::string_view prepared, const RttyTxSettings& s) {
  if (s.sampleRate <= 0 || s.baud <= 0 || s.stopBits < 1 || s.amplitude <= 0 ||
      s.amplitude > 1 || s.markHz <= 0 || s.spaceHz <= 0 ||
      s.markHz >= s.sampleRate / 2.0 || s.spaceHz >= s.sampleRate / 2.0)
    return {};
  // Bit levels: true = mark. Each code is start (space), 5 data bits LSB
  // first, then stop (mark) for stopBits.
  struct Run { bool mark; double bits; };
  std::vector<Run> runs;
  runs.push_back({true, s.leadSeconds * s.baud});
  for (const auto code : codesFor(prepared, s.unshiftOnSpace)) {
    runs.push_back({false, 1.0});
    for (int bit = 0; bit < 5; ++bit) runs.push_back({((code >> bit) & 1) != 0, 1.0});
    runs.push_back({true, s.stopBits});
  }
  runs.push_back({true, s.tailSeconds * s.baud});

  const double samplesPerBit = s.sampleRate / s.baud;
  double totalBits = 0.0;
  for (const auto& run : runs) totalBits += run.bits;
  const auto total = static_cast<std::size_t>(std::llround(totalBits * samplesPerBit));
  std::vector<float> out(total);
  const std::size_t ramp = static_cast<std::size_t>(s.sampleRate / 200);  // 5 ms
  double phase = 0.0;
  double boundary = 0.0;  // in bits
  std::size_t runIndex = 0;
  double runEnd = runs.empty() ? 0.0 : runs[0].bits;
  for (std::size_t i = 0; i < total; ++i) {
    const double bitTime = (static_cast<double>(i) + 0.5) / samplesPerBit;
    while (runIndex + 1 < runs.size() && bitTime >= runEnd) {
      boundary = runEnd;
      ++runIndex;
      runEnd = boundary + runs[runIndex].bits;
    }
    const double hz = runs[runIndex].mark ? s.markHz : s.spaceHz;
    phase += 2.0 * std::numbers::pi * hz / s.sampleRate;
    if (phase > 2.0 * std::numbers::pi) phase -= 2.0 * std::numbers::pi;
    double gain = s.amplitude;
    if (ramp > 0) {
      const auto fromEnd = total - 1 - i;
      gain *= std::min({1.0, static_cast<double>(i) / ramp, static_cast<double>(fromEnd) / ramp});
    }
    out[i] = static_cast<float>(gain * std::sin(phase));
  }
  return out;
}

}  // namespace shdigi::rtty
