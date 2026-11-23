// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/AsyncDecoder.hpp"
#include "shdigi/decoder/ReceiverDecodePipeline.hpp"

#include <cstdlib>
#include <iostream>

namespace {
void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}
}  // namespace

int main() {
  shdigi::NativeDecoder native;
  const auto invalid = native.decode({.receiver = "main",
                                      .windowSequence = 1,
                                      .samples = {}});
  require(!invalid.succeeded(), "empty window must fail safely");
  require(invalid.receiver == "main" && invalid.windowSequence == 1,
          "native result must retain receiver identity and sequence");

  shdigi::AsyncDecoder async(2, 4);
  auto mainFuture = async.submit({.receiver = "main",
                                  .windowSequence = 20,
                                  .mode = shdigi::DigitalMode::ft8,
                                  .samples = std::vector<float>(100)});
  auto subFuture = async.submit({.receiver = "sub",
                                 .windowSequence = 41,
                                 .mode = shdigi::DigitalMode::ft4,
                                 .samples = std::vector<float>(100)});
  require(mainFuture.has_value() && subFuture.has_value(),
          "dual receiver jobs must be accepted");
  const auto main = mainFuture->get();
  const auto sub = subFuture->get();
  require(main.receiver == "main" && main.windowSequence == 20,
          "Main result identity must survive async decode");
  require(sub.receiver == "sub" && sub.windowSequence == 41,
          "Sub result identity must survive async decode");
  require(!main.succeeded() && !sub.succeeded(),
          "short test windows must be rejected by native validation");

  async.shutdown();
  require(!async.submit({.receiver = "main"}).has_value(),
          "shutdown decoder must reject new work");

  shdigi::AsyncDecoder pipelineDecoder(2, 4);
  shdigi::ReceiverDecodePipeline pipeline("main", shdigi::DigitalMode::ft8,
                                          pipelineDecoder);
  std::vector<float> silentWindow(162'000, 0.0F);
  auto submission = pipeline.ingest({.receiver = "main",
                                     .firstSampleEpochNanoseconds =
                                         900'000'000'000LL,
                                     .samples = silentWindow});
  require(submission.decode.has_value(),
          "completed PCM window must submit a decode job");
  const auto pipelineResult = submission.decode->get();
  require(pipelineResult.receiver == "main" &&
              pipelineResult.windowSequence == 1,
          "pipeline decode must retain window identity");
  require(pipelineResult.succeeded() && pipelineResult.messages.empty(),
          "silence must complete safely with no false decode");
  require(pipelineResult.decodeMilliseconds > 0.0 &&
              pipelineResult.queuedMilliseconds >= 0.0,
          "async timing must report decode work separately from queue delay");
  pipelineDecoder.shutdown();
  std::cout << "shdigi_decoder_wrapper_tests: PASS\n";
  return EXIT_SUCCESS;
}
