// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomTxAudioStream.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "shdigi/ftx/WaveformGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {
void require(bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}
int sampleAt(const shdigi::icom::Bytes& packet, std::size_t index) {
  const int value = shdigi::icom::NetworkPacketCodec::littleEndian16(packet, 24 + index * 2);
  return value >= 32768 ? value - 65536 : value;
}
}  // namespace

int main() {
  using namespace shdigi::icom;
  constexpr auto step = TxAudioStream::frameNanoseconds;
  TxAudioStream stream;
  require(!stream.poll(0, 0) && !stream.nextDeadline(), "idle stream emits nothing");
  for (auto mode : {shdigi::DigitalMode::ft8, shdigi::DigitalMode::ft4}) {
    const auto encoded = shdigi::ftx::encodeMessage(mode, "N1SK AA5SH -09");
    require(encoded.succeeded(), "FT8/FT4 message must encode");
    const auto waveform = shdigi::ftx::generateWaveform(mode, encoded.tones, 1500, 0.5);
    constexpr std::int64_t start = 1'000'000'000;
    require(stream.start(waveform.samples, waveform.sampleRateHz, 0.5, start,
                         0x12345678, 0x90abcdef, 65535), "generated waveform must arm");
    require(!stream.poll(start - 1, 9), "audio must not be emitted before start");
    const auto count = (waveform.samples.size() + 239) / 240;
    for (std::size_t i = 0; i < count; ++i) {
      const auto due = start + static_cast<std::int64_t>(i) * step;
      require(stream.nextDeadline() == due, "deadlines must not drift");
      const auto packet = stream.poll(due, static_cast<std::uint16_t>(100 + i * 2));
      require(packet && packet->size() == 504, "each due frame must emit one packet");
      require(NetworkPacketCodec::littleEndian16(*packet, 6) ==
                  static_cast<std::uint16_t>(100 + i * 2) &&
              NetworkPacketCodec::bigEndian16(*packet, 18) ==
                  static_cast<std::uint16_t>(65535 + i),
              "audio sequence must wrap independently of session transport sequence");
      for (std::size_t j = 0; j < 240; ++j) {
        const auto index = i * 240 + j;
        const auto expected = index < waveform.samples.size()
            ? std::lround(static_cast<double>(waveform.samples[index]) * 0.5 * 32768.0) : 0;
        require(sampleAt(*packet, j) == expected,
                "PCM loopback must retain every waveform sample with gain and zero padding");
      }
      require(!stream.poll(due, 0), "repeated poll must not duplicate a frame");
    }
    require(stream.state() == TxAudioState::active, "final frame must drain before completion");
    require(!stream.poll(*stream.nextDeadline(), 0) &&
                stream.state() == TxAudioState::complete && !stream.nextDeadline(),
            "completion must wait until the final frame duration has elapsed");
  }

  {
    TxAudioStream ramp;
    std::vector<float> tone(720, 0.5F);
    require(ramp.start(tone, 12000, 0.01, 0, 1, 2), "calibration stream starts low");
    auto low = ramp.poll(0, 0);
    require(low && sampleAt(*low, 0) == 164, "first packet uses initial gain");
    require(ramp.setGain(0.5), "active stream permits a gain update");
    auto high = ramp.poll(step, 1);
    require(high && sampleAt(*high, 0) == 8192,
            "gain update changes the next packet without restarting or resending samples");
    require(!ramp.setGain(1.01) && !ramp.setGain(std::numeric_limits<double>::quiet_NaN()),
            "unsafe gain updates must be rejected");
    auto unchanged = ramp.poll(step * 2, 2);
    require(unchanged && sampleAt(*unchanged, 0) == 8192, "rejected gain must preserve the previous value");
    ramp.cancel();
    require(!ramp.setGain(0.1) && !ramp.poll(step * 3, 3), "gain changes cannot restart cancelled audio");
  }
  std::vector<float> pcm(241, 1.0F);
  pcm[0] = -1.0F;
  require(stream.start(pcm, 12000, 1, 0, 1, 2), "partial final frame is supported");
  auto packet = stream.poll(0, 0);
  require(packet && sampleAt(*packet, 0) == -32768 && sampleAt(*packet, 1) == 32767,
          "full scale must saturate safely without integer overflow");
  packet = stream.poll(step, 1);
  require(packet && sampleAt(*packet, 0) == 32767 && sampleAt(*packet, 1) == 0 &&
              sampleAt(*packet, 239) == 0, "final partial packet must be padded with silence");
  stream.cancel();
  require(stream.state() == TxAudioState::cancelled && !stream.poll(step * 2, 2) &&
              !stream.nextDeadline(), "cancel during drain must stop and clear deadlines");
  require(stream.start(pcm, 12000, 0, 0, 1, 2), "zero gain is valid");
  packet = stream.poll(0, 0);
  require(packet && std::all_of(packet->begin() + 24, packet->end(),
              [](auto b) { return b == 0; }), "zero gain emits silence");
  stream.cancel();
  require(!stream.poll(step, 1), "cancel must suppress queued audio");

  require(stream.start(pcm, 12000, 1, 0, 1, 2), "stream can restart after cancel");
  require(!stream.poll(step, 0) && stream.state() == TxAudioState::fault &&
              !stream.error().empty() && !stream.poll(step * 2, 0),
          "missed frame must fault permanently instead of sending a catch-up burst");
  require(stream.start(pcm, 12000, 1, step, 1, 2), "future start must arm");
  stream.cancel();
  require(!stream.poll(step, 0), "cancellation before start must suppress the first packet");
  require(stream.start(pcm, 12000, 1, 0, 1, 2), "jitter test must arm");
  require(stream.poll(1'000'000, 0).has_value() && stream.nextDeadline() == step,
          "small scheduler jitter must preserve the original time base");
  require(!stream.poll(step - 1, 1), "next packet must wait for its original deadline");
  require(!stream.poll(step * 2, 1) && stream.state() == TxAudioState::fault,
          "a missed mid-stream frame must abort without emitting the remaining samples");
  require(stream.start(pcm, 12000, 1, step, 1, 2), "stream can restart after fault");
  require(!stream.poll(10, 0) && !stream.poll(9, 0) &&
              stream.state() == TxAudioState::fault, "backward monotonic clock must fault");
  require(stream.start(pcm, 12000, 1, 0, 1, 2), "valid stream must arm");
  require(!stream.start(pcm, 12000, 1, 0, 1, 2) &&
              stream.state() == TxAudioState::fault && !stream.poll(0, 0),
          "rearming an active stream must discard the old transmission");

  for (double gain : {-0.1, 1.1, std::numeric_limits<double>::quiet_NaN(),
                       std::numeric_limits<double>::infinity()})
    require(!stream.start(pcm, 12000, gain, 0, 1, 2), "invalid gain must fail");
  for (float sample : {-1.1F, 1.1F, std::numeric_limits<float>::quiet_NaN(),
                        std::numeric_limits<float>::infinity()}) {
    pcm.back() = sample;
    require(!stream.start(pcm, 12000, 1, 0, 1, 2) && !stream.poll(0, 0),
            "any invalid sample must reject the entire waveform before emission");
  }
  pcm.back() = 0;
  require(!stream.start({}, 12000, 1, 0, 1, 2) &&
              !stream.start(pcm, 48000, 1, 0, 1, 2) &&
              !stream.start(pcm, 12000, 1, -1, 1, 2) &&
              !stream.start(pcm, 12000, 1, std::numeric_limits<std::int64_t>::max(), 1, 2),
          "empty waveform, wrong rate and invalid clock bounds must fail");
  std::vector<float> limit(TxAudioStream::maximumSamples, 0);
  require(stream.start(limit, 12000, 1, 0, 1, 2), "15 second bound must be accepted");
  stream.cancel();
  limit.push_back(0);
  require(!stream.start(limit, 12000, 1, 0, 1, 2), "audio over 15 seconds must fail");
  std::cout << "shdigi_icom_tx_audio_tests: PASS\n";
}
