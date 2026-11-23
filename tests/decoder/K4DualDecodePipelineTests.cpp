// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/K4DualDecodePipeline.hpp"

#include <cstdint>
#include <cstdlib>
#include <future>
#include <iostream>
#include <optional>
#include <vector>

namespace {
void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}
}  // namespace

int main() {
  constexpr std::uint32_t framesPerPacket = 1'440;

  shdigi::AsyncDecoder decoder(1, 2);
  shdigi::K4DualDecodePipeline pipeline(
      decoder, "k4.main", "k4.sub", shdigi::DigitalMode::ft8,
      shdigi::DigitalMode::ft4);
  std::optional<std::future<shdigi::DecodeBatch>> completed;
  constexpr std::int64_t slotStart = 300'000'000'000LL;
  constexpr std::int64_t packetDuration = 120'000'000LL;
  for (int index = 0; index < 50; ++index) {
    shdigi::RadioPcmFrame frame{
        .main = std::vector<float>(framesPerPacket),
        .sub = std::vector<float>(framesPerPacket),
        .firstSampleEpochNanoseconds = slotStart + index * packetDuration,
        .sampleRate = 12'000};
    auto result = pipeline.ingest(frame);
    require(result && !result.audioDiscontinuity,
            "continuous K4 packets must feed both receivers");
    require(!result.main.rejectedFrame && !result.sub.rejectedFrame,
            "K4 Main/Sub receiver identities must match their pipelines");
    require(!result.main.decode,
            "Main FT8 must not complete at the Sub FT4 early boundary");
    if (result.sub.decode) completed = std::move(result.sub.decode);
  }
  require(completed.has_value(),
          "six seconds of K4 Sub audio must submit an FT4 window");
  const auto decoded = completed->get();
  require(decoded.receiver == "k4.sub" &&
              decoded.mode == shdigi::DigitalMode::ft4 &&
              decoded.windowSequence == 1,
          "K4 Sub identity and independent mode must survive native decode");
  require(decoded.succeeded() && decoded.messages.empty(),
          "silent K4 Sub audio must decode safely without false messages");

  pipeline.reset();
  pipeline.setSubEnabled(false);
  for (int index = 0; index < 50; ++index) {
    shdigi::RadioPcmFrame frame{
        .main = std::vector<float>(framesPerPacket),
        .sub = std::vector<float>(framesPerPacket),
        .firstSampleEpochNanoseconds = slotStart + index * packetDuration,
        .sampleRate = 12'000};
    auto result = pipeline.ingest(frame);
    require(result && !result.sub.decode && result.subAudio.empty(),
            "disabling Sub must stop its decode work and waterfall audio");
    require(result.mainAudio.size() == framesPerPacket,
            "Main waterfall audio must remain available with Sub disabled");
  }
  pipeline.setSubEnabled(true);
  pipeline.reset();
  bool resumed = false;
  for (int index = 0; index < 50; ++index) {
    shdigi::RadioPcmFrame frame{
        .main = std::vector<float>(framesPerPacket),
        .sub = std::vector<float>(framesPerPacket),
        .firstSampleEpochNanoseconds = slotStart + index * packetDuration,
        .sampleRate = 12'000};
    auto result = pipeline.ingest(frame);
    if (result.sub.decode) {
      const auto batch = result.sub.decode->get();
      require(batch.succeeded() && batch.receiver == "k4.sub",
              "resumed Sub decode must complete successfully with its receiver identity");
      resumed = true;
    }
  }
  require(resumed, "Sub decode must resume after enabling it again");
  decoder.shutdown();
  std::cout << "shdigi_k4_dual_decode_tests: PASS\n";
  return EXIT_SUCCESS;
}
