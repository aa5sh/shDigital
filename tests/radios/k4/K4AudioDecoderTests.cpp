// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4AudioDecoder.hpp"
#include "shdigi/radios/k4/K4AudioStream.hpp"

#include <opus.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {
void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

double energy(const std::vector<float>& samples) {
  double sum = 0.0;
  for (const float sample : samples) sum += sample * sample;
  return sum;
}
}  // namespace

int main() {
  shdigi::k4::AudioDecoder decoder;

  const std::vector<std::uint8_t> raw16{
      1, 1, 0x34, 1, 2, 0, 0,
      0x00, 0x10, 0x00, 0xf0,
      0x00, 0x20, 0x00, 0xe0};
  const auto raw = decoder.decode(raw16);
  require(raw && raw.frame.metadata.encodingMode == 1 &&
              raw.frame.metadata.sequence == 0x34 &&
              raw.frame.metadata.frameSamples == 2 &&
              raw.frame.metadata.sampleRateCode == 0,
          "K4 audio header metadata must parse");
  require(raw.frame.main.size() == 2 && raw.frame.sub.size() == 2,
          "stereo samples must split into equal receiver channels");
  require(raw.frame.main[0] > 0.0F && raw.frame.sub[0] < 0.0F &&
              raw.frame.main[1] > raw.frame.main[0] &&
              raw.frame.sub[1] < raw.frame.sub[0],
          "Main/left and Sub/right samples must not cross-wire");

  shdigi::k4::AudioStream stream;
  auto timedPacket = raw16;
  timedPacket[2] = 0;
  const auto timedFirst = stream.ingest(timedPacket, 1'000'000'000);
  require(timedFirst && !timedFirst.pcm.discontinuity,
          "first K4 audio packet must establish the sample clock");
  timedPacket[2] = 1;
  const auto timedSecond = stream.ingest(timedPacket, 1'100'000'000);
  require(timedSecond && !timedSecond.pcm.discontinuity &&
              timedSecond.pcm.firstSampleEpochNanoseconds == 1'000'000'000,
          "LAN arrival jitter must not perturb the reconstructed sample clock");
  timedPacket[2] = 2;
  const auto timedDrift = stream.ingest(timedPacket, 3'100'000'000);
  require(timedDrift && timedDrift.pcm.discontinuity &&
              timedDrift.pcm.droppedPackets == 0 &&
              timedDrift.pcm.firstSampleEpochNanoseconds > 3'000'000'000,
          "a large wall-clock shift without packet loss must re-anchor RX audio");
  timedPacket[2] = 5;
  const auto timedGap = stream.ingest(timedPacket, 1'200'000'000);
  require(timedGap && timedGap.pcm.discontinuity &&
              timedGap.pcm.droppedPackets == 2,
          "K4 sequence gaps must be reported and re-anchor the sample clock");

  int error = OPUS_OK;
  OpusEncoder* encoder = opus_encoder_create(12'000, 2, OPUS_APPLICATION_AUDIO,
                                              &error);
  require(encoder != nullptr && error == OPUS_OK,
          "test Opus encoder must initialize");
  constexpr int frameCount = 240;
  std::vector<float> input(frameCount * 2);
  for (int index = 0; index < frameCount; ++index) {
    input[index * 2] = 0.02F * std::sin(
        2.0 * 3.14159265358979323846 * 1'000.0 * index / 12'000.0);
    input[index * 2 + 1] = 0.0F;
  }
  std::vector<unsigned char> encoded(1'500);
  const int encodedBytes = opus_encode_float(
      encoder, input.data(), frameCount, encoded.data(),
      static_cast<opus_int32>(encoded.size()));
  opus_encoder_destroy(encoder);
  require(encodedBytes > 0, "test audio must encode as Opus");

  std::vector<std::uint8_t> opusPayload{1, 1, 1, 3, 240, 0, 0};
  opusPayload.insert(opusPayload.end(), encoded.begin(),
                     encoded.begin() + encodedBytes);
  const auto opus = decoder.decode(opusPayload);
  require(opus && opus.frame.main.size() == frameCount &&
              opus.frame.sub.size() == frameCount,
          "K4 Opus packet must decode to 12 kHz Main/Sub PCM");
  require(energy(opus.frame.main) > energy(opus.frame.sub) * 10.0,
          "Opus Main/left signal must remain isolated from Sub/right");

  require(!decoder.decode(std::vector<std::uint8_t>{1, 1, 0, 9, 1, 0, 0, 1}),
          "unknown K4 encoding mode must be rejected");
  require(!decoder.decode(std::vector<std::uint8_t>{0, 1, 0, 3, 1, 0, 0, 1}),
          "non-audio K4 payload must be rejected");

  std::cout << "shdigi_k4_audio_tests: PASS\n";
  return EXIT_SUCCESS;
}
