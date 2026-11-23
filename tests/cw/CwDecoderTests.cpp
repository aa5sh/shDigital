// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/cw/CwDecoderBackend.hpp"
#include "shdigi/cw/RationalResampler.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {

void require(const bool condition, const std::string& message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

// Keyed Morse at 12 kHz with 5 ms raised-cosine edges and a little noise.
std::vector<float> morse(const std::string& text, const double wpm, const double pitchHz) {
  static const std::map<char, std::string> code{
      {'A', ".-"},    {'B', "-..."},  {'C', "-.-."},  {'D', "-.."},   {'E', "."},
      {'F', "..-."},  {'G', "--."},   {'H', "...."},  {'I', ".."},    {'J', ".---"},
      {'K', "-.-"},   {'L', ".-.."},  {'M', "--"},    {'N', "-."},    {'O', "---"},
      {'P', ".--."},  {'Q', "--.-"},  {'R', ".-."},   {'S', "..."},   {'T', "-"},
      {'U', "..-"},   {'V', "...-"},  {'W', ".--"},   {'X', "-..-"},  {'Y', "-.--"},
      {'Z', "--.."},  {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"},
      {'4', "....-"}, {'5', "....."}, {'6', "-...."}, {'7', "--..."}, {'8', "---.."},
      {'9', "----."}};
  const int rate = shdigi::cw::kInputSampleRate;
  const int unit = static_cast<int>(std::lround(rate * 1.2 / wpm));
  std::vector<bool> keyed;
  const auto add = [&](const bool on, const int units) { keyed.insert(keyed.end(), static_cast<std::size_t>(units * unit), on); };
  add(false, 14);
  for (const char c : text) {
    if (c == ' ') { add(false, 4); continue; }  // 3 already follow each letter
    const auto& symbols = code.at(c);
    for (std::size_t i = 0; i < symbols.size(); ++i) {
      add(true, symbols[i] == '.' ? 1 : 3);
      add(false, i + 1 < symbols.size() ? 1 : 3);
    }
  }
  add(false, 14);
  std::vector<float> out(keyed.size());
  double envelope = 0.0;
  const double step = 1.0 / (0.005 * rate);
  unsigned noise = 12345;
  for (std::size_t n = 0; n < keyed.size(); ++n) {
    envelope = keyed[n] ? std::min(1.0, envelope + step) : std::max(0.0, envelope - step);
    noise = noise * 1103515245u + 12345u;
    const double white = (static_cast<double>((noise >> 8) & 0xFFFF) / 65535.0 - 0.5) * 0.02;
    out[n] = static_cast<float>(0.3 * envelope * std::sin(2.0 * std::numbers::pi * pitchHz * n / rate) + white);
  }
  return out;
}

double toneRms(const double hz, shdigi::cw::RationalResampler& resampler) {
  std::vector<float> input(12'000 * 2);
  for (std::size_t n = 0; n < input.size(); ++n)
    input[n] = static_cast<float>(std::sin(2.0 * std::numbers::pi * hz * n / 12'000.0));
  std::vector<float> output;
  resampler.reset();
  resampler.process(input, output);
  double sum = 0.0;
  std::size_t count = 0;
  for (std::size_t n = output.size() / 4; n < output.size(); ++n, ++count) sum += output[n] * output[n];
  return std::sqrt(sum / static_cast<double>(count));
}

void resamplerTests() {
  shdigi::cw::RationalResampler resampler(4, 15, 12'000, 1600.0, 700.0);
  std::vector<float> input(12'000, 0.0f), output;
  resampler.process(input, output);
  require(output.size() == 3'200, "12 kHz to 3.2 kHz must produce 3200 samples per second");
  // Chunk boundaries must not change the output count.
  resampler.reset();
  output.clear();
  for (int i = 0; i < 100; ++i) resampler.process(std::span(input).subspan(static_cast<std::size_t>(i) * 120, 120), output);
  require(output.size() == 3'200, "chunked resampling must produce the same sample count");
  const double pass = toneRms(700.0, resampler);
  require(std::abs(pass - 1.0 / std::sqrt(2.0)) < 0.02, "a 700 Hz tone must pass at unity gain");
  const double stop = toneRms(2'500.0, resampler);
  require(stop < 0.002, "a 2500 Hz tone must be rejected before it aliases into the CW band");
}

void ggmorseTests() {
  const auto backends = shdigi::cw::availableBackends();
  require(!backends.empty() && backends.front().key == "ggmorse", "ggmorse must be the first backend");
  auto backend = shdigi::cw::createBackend("ggmorse", {});
  require(backend != nullptr, "ggmorse backend must be available");
  std::string error;
  require(backend->prepare(error), "ggmorse prepare must succeed");
  const auto audio = morse("CQ CQ DE AA5SH AA5SH K", 20.0, 650.0);
  std::string decoded;
  std::vector<shdigi::cw::CwTextChunk> chunks;
  // Feed in radio-sized 20 ms frames.
  for (std::size_t offset = 0; offset < audio.size(); offset += 240) {
    chunks.clear();
    const auto count = std::min<std::size_t>(240, audio.size() - offset);
    backend->process(std::span(audio).subspan(offset, count), chunks);
    for (const auto& chunk : chunks) decoded += chunk.text;
  }
  std::cout << "ggmorse decoded: \"" << decoded << "\" pitch " << backend->estimatedPitchHz()
            << " Hz speed " << backend->estimatedSpeedWpm() << " WPM\n";
  require(decoded.find("AA5SH") != std::string::npos, "ggmorse must decode the callsign");
  require(std::abs(backend->estimatedPitchHz() - 650.0f) < 40.0f, "ggmorse must estimate the pitch");
  require(std::abs(backend->estimatedSpeedWpm() - 20.0f) < 5.0f, "ggmorse must estimate the speed");
  require(shdigi::cw::createBackend("nonexistent", {}) == nullptr, "unknown backends must be rejected");
}

// The neural models are downloaded on demand, so this runs only when
// SHDIGI_CW_MODEL_DIR has deepfist/ and deepcw/ subdirectories with them.
void neuralTests() {
  const char* root = std::getenv("SHDIGI_CW_MODEL_DIR");
  bool any = false;
  for (const auto& info : shdigi::cw::availableBackends()) {
    if (!info.needsModel) continue;
    any = true;
    if (!root) {
      std::cout << info.key << ": skipped (set SHDIGI_CW_MODEL_DIR)\n";
      continue;
    }
    auto backend = shdigi::cw::createBackend(info.key, std::string(root) + "/" + info.key);
    require(backend != nullptr, info.key + " backend must be created");
    std::string error;
    require(backend->prepare(error), info.key + " must load its model: " + error);
    auto audio = morse("CQ CQ DE AA5SH AA5SH K", 22.0, 700.0);
    // Trailing quiet lets the streaming committers settle their text.
    const auto tail = morse("", 22.0, 700.0);
    for (int i = 0; i < 4; ++i) audio.insert(audio.end(), tail.begin(), tail.end());
    std::string decoded;
    std::vector<shdigi::cw::CwTextChunk> chunks;
    for (std::size_t offset = 0; offset < audio.size(); offset += 2'400) {
      chunks.clear();
      backend->process(std::span(audio).subspan(offset, std::min<std::size_t>(2'400, audio.size() - offset)), chunks);
      for (const auto& chunk : chunks) decoded += chunk.text;
    }
    std::cout << info.key << " decoded: \"" << decoded << "\" pitch " << backend->estimatedPitchHz()
              << " Hz speed " << backend->estimatedSpeedWpm() << " WPM\n";
    require(decoded.find("AA5SH") != std::string::npos, info.key + " must decode the callsign");
  }
  if (!any) std::cout << "neural CW decoders: not built (no ONNX Runtime)\n";
}

}  // namespace

int main() {
  resamplerTests();
  ggmorseTests();
  neuralTests();
  std::cout << "CW decoder tests passed\n";
  return EXIT_SUCCESS;
}
