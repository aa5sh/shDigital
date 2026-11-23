// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/ftx/WaveformGenerator.hpp"
#include "shdigi/radios/k4/K4FrameCodec.hpp"
#include "shdigi/radios/k4/K4TxAudioPacketizer.hpp"

#include <opus.h>

#include <algorithm>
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

double normalizedCorrelation(const std::vector<float>& left,
                             const std::vector<float>& right,
                             const std::size_t leftOffset,
                             const std::size_t rightOffset,
                             const std::size_t count) {
  double product = 0.0, leftEnergy = 0.0, rightEnergy = 0.0;
  for (std::size_t index = 0; index < count; ++index) {
    const auto l = left[leftOffset + index];
    const auto r = right[rightOffset + index];
    product += l * r;
    leftEnergy += l * l;
    rightEnergy += r * r;
  }
  return product / std::sqrt(leftEnergy * rightEnergy);
}

double bestBoundedCorrelation(const std::vector<float>& expected,
                              const std::vector<float>& recovered) {
  double best = -1.0;
  for (std::size_t delay = 0; delay <= 240; ++delay) {
    const auto count = expected.size() - delay;
    best = std::max(best, normalizedCorrelation(expected, recovered,
                                                0, delay, count));
  }
  return best;
}
}  // namespace

int main() {
  const auto encoded = shdigi::ftx::encodeMessage(
      shdigi::DigitalMode::ft8, "N1SK AA5SH -09");
  require(encoded.succeeded(), "test message must encode");
  const auto waveform = shdigi::ftx::generateWaveform(
      shdigi::DigitalMode::ft8, encoded.tones, 1500.0, 0.25);
  constexpr std::size_t partialOffset = 1'200;
  const shdigi::k4::TxAudioPacketizer packetizer;
  const auto packetized = packetizer.packetize(
      waveform.samples, partialOffset, 250);
  require(packetized.succeeded() && packetized.packets.size() == 209,
          "partial FT8 waveform must produce the bounded 60 ms packet count");
  require(packetized.packets.front().sequence == 250 &&
              packetized.packets[6].sequence == 0 &&
              packetized.packets[1].deadlineOffsetNanoseconds == 60'000'000 &&
              packetized.packets.front().sourceSampleOffset == partialOffset,
          "packet sequence, source offset, and pacing deadline must be explicit");

  int error = OPUS_OK;
  OpusDecoder* decoder = opus_decoder_create(12'000, 1, &error);
  require(decoder != nullptr && error == OPUS_OK,
          "mono loopback decoder must initialize");
  std::vector<float> recovered;
  recovered.reserve(packetized.packets.size() * 720);
  shdigi::k4::FrameCodec framing;
  for (const auto& packet : packetized.packets) {
    framing.append(packet.framedPacket);
    const auto frames = framing.takeFrames();
    require(frames.size() == 1 && frames[0] == packet.payload,
            "every TX packet must round-trip through K4 framing");
    require(packet.payload.size() > 7 && packet.payload[0] == 1 &&
                packet.payload[1] == 1 && packet.payload[2] == packet.sequence &&
                packet.payload[3] == 3 && packet.payload[4] == 0xd0 &&
                packet.payload[5] == 0x02 && packet.payload[6] == 0,
            "K4 TX audio header must describe 720-sample mono Opus");
    float decoded[720]{};
    const int count = opus_decode_float(
        decoder, packet.payload.data() + 7,
        static_cast<opus_int32>(packet.payload.size() - 7), decoded, 720, 0);
    require(count == 720, "each K4 TX Opus packet must decode to 60 ms");
    recovered.insert(recovered.end(), decoded, decoded + count);
  }
  opus_decoder_destroy(decoder);
  recovered.resize(waveform.samples.size() - partialOffset);
  const std::vector<float> expected(waveform.samples.begin() + partialOffset,
                                    waveform.samples.end());
  require(bestBoundedCorrelation(expected, recovered) > 0.95,
          "Opus loopback must retain the waveform after bounded codec delay");
  require(!packetizer.packetize(waveform.samples, waveform.samples.size()).succeeded(),
          "an out-of-range partial-waveform offset must fail closed");
  std::cout << "shdigi_k4_tx_audio_tests: PASS\n";
  return EXIT_SUCCESS;
}
