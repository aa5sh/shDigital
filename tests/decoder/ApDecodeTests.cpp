// SPDX-License-Identifier: GPL-3.0-or-later
// A priori (AP) decoding: a weak reply decodes when its calls are known, a
// wrong or out-of-window hypothesis decodes nothing, and noise stays quiet;
// full-message hypotheses reach further and never mistake another message.
#include "shdigi/decoder/NativeDecoder.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/ftx/WaveformGenerator.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

namespace {
void require(const bool condition, const char* message) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    std::exit(1);
  }
}

// Gaussian noise from mt19937 by Box-Muller: the same samples on every
// standard library, unlike std::normal_distribution.
std::vector<float> noiseWindow(const std::uint32_t seed) {
  std::mt19937 random(seed);
  const auto uniform = [&] { return (static_cast<double>(random()) + 0.5) / 4294967296.0; };
  std::vector<float> samples(180'000);
  for (std::size_t i = 0; i < samples.size(); i += 2) {
    const double radius = std::sqrt(-2.0 * std::log(uniform()));
    const double angle = 6.283185307179586 * uniform();
    samples[i] = static_cast<float>(radius * std::cos(angle));
    samples[i + 1] = static_cast<float>(radius * std::sin(angle));
  }
  return samples;
}

const std::string replyText = "AA5SH K1ABC R-12";
constexpr float centerHz = 1500.0F + 3.5F * 6.25F;

std::vector<float> weakReply(const std::uint32_t seed, const double snrDb,
                             const std::string& text = replyText) {
  const auto encoded = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, text);
  const auto waveform = shdigi::ftx::generateWaveform(shdigi::DigitalMode::ft8, encoded.tones, 1500.0, 0.5);
  // Unit noise; SNR is signal power over noise power in 2500 Hz.
  const double scale = 2.0 * std::sqrt(2.0 * std::pow(10.0, snrDb / 10.0) * 2500.0 / 6000.0);
  auto samples = noiseWindow(seed);
  for (std::size_t i = 0; i < waveform.samples.size(); ++i)
    samples[6'000 + i] += static_cast<float>(scale * waveform.samples[i]);
  return samples;
}

shdigi::ApHypothesis partner(const char* text, const float low, const float high,
                             const shdigi::ApFields fields = shdigi::ApFields::call1AndCall2) {
  const auto encoded = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, text);
  require(encoded.succeeded() && encoded.payload.size() == 77, "template must encode");
  return shdigi::makeApHypothesis(encoded.payload, fields, low, high);
}

shdigi::DecodeBatch decode(const std::vector<float>& samples, std::vector<shdigi::ApHypothesis> ap) {
  const shdigi::NativeDecoder decoder;
  shdigi::DecodeRequest request{.receiver = "main", .mode = shdigi::DigitalMode::ft8, .samples = samples};
  request.apHypotheses = std::move(ap);
  auto batch = decoder.decode(request);
  require(batch.error.empty(), "decode must succeed");
  return batch;
}

bool found(const shdigi::DecodeBatch& batch, const std::string& text, const bool ap) {
  for (const auto& message : batch.messages)
    if (message.text == text && message.apDecoded() == ap) return true;
  return false;
}

bool anyAp(const shdigi::DecodeBatch& batch) {
  for (const auto& message : batch.messages)
    if (message.apDecoded()) return true;
  return false;
}
}  // namespace

int main() {
  const auto right = partner("AA5SH K1ABC RRR", centerHz - 50.0F, centerHz + 50.0F);
  const auto wrong = partner("AA5SH W9XYZ RRR", centerHz - 50.0F, centerHz + 50.0F);
  const auto elsewhere = partner("AA5SH K1ABC RRR", 2000.0F, 2100.0F);
  int normal = 0, assisted = 0;
  for (std::uint32_t seed = 1; seed <= 4; ++seed) {
    const auto samples = weakReply(seed, -21.0);
    const auto plain = decode(samples, {});
    require(!anyAp(plain), "no AP flag without hypotheses");
    normal += found(plain, replyText, false);
    const auto withAp = decode(samples, {right});
    assisted += found(withAp, replyText, false) || found(withAp, replyText, true);
    for (const auto& message : withAp.messages)
      require(!message.apDecoded() || message.text == replyText, "an AP decode must be the true message");
    require(!anyAp(decode(samples, {wrong})), "a wrong partner call must not decode");
    require(!anyAp(decode(samples, {elsewhere})), "a hypothesis applies only in its window");
  }
  std::printf("-21 dB: normal %d/4, with AP %d/4\n", normal, assisted);
  require(assisted >= 3 && assisted > normal, "AP must recover weak replies normal decoding misses");

  const auto mine = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, "AA5SH K1ABC RRR");
  const auto anyCaller = shdigi::makeApHypothesis(mine.payload, shdigi::ApFields::call1);
  for (std::uint32_t seed = 100; seed < 106; ++seed)
    require(!anyAp(decode(noiseWindow(seed), {right, anyCaller})), "noise must not AP decode");
  // Full messages: the partner's closing message, near their frequency, is
  // found below the acquisition threshold; a repeated report is not taken
  // for a closing message.
  std::vector<shdigi::ApHypothesis> closings;
  for (const char* text : {"AA5SH K1ABC RRR", "AA5SH K1ABC RR73", "AA5SH K1ABC 73"})
    closings.push_back(partner(text, centerHz - 50.0F, centerHz + 50.0F, shdigi::ApFields::fullMessage));
  int fullNormal = 0, fullAssisted = 0;
  for (std::uint32_t seed = 11; seed <= 14; ++seed) {
    const auto samples = weakReply(seed, -22.5, "AA5SH K1ABC RR73");
    fullNormal += found(decode(samples, {}), "AA5SH K1ABC RR73", false);
    const auto withAp = decode(samples, closings);
    fullAssisted += found(withAp, "AA5SH K1ABC RR73", true) || found(withAp, "AA5SH K1ABC RR73", false);
    for (const auto& message : withAp.messages)
      require(!message.apDecoded() || message.text == "AA5SH K1ABC RR73", "a full-message AP decode must be the sent one");
    for (const char* other : {"AA5SH K1ABC R-07", "AA5SH K1ABC -12"})
      require(!anyAp(decode(weakReply(seed, -21.0, other), closings)),
              "another message from the partner must not become a closing message");
  }
  std::printf("-22.5 dB RR73: normal %d/4, full-message AP %d/4\n", fullNormal, fullAssisted);
  require(fullAssisted >= 2 && fullAssisted > fullNormal, "full-message AP must reach below normal decoding");
  for (std::uint32_t seed = 200; seed < 206; ++seed)
    require(!anyAp(decode(noiseWindow(seed), closings)), "noise must not match a closing message");
  std::puts("AP decode tests passed");
  return 0;
}
