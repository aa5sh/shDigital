// SPDX-License-Identifier: Apache-2.0
#include "shdigi/radios/k4/K4CatCodec.hpp"
#include "shdigi/radios/k4/K4DiscoveryCodec.hpp"
#include "shdigi/radios/k4/K4FrameCodec.hpp"
#include "shdigi/radios/k4/K4SessionProtocol.hpp"
#include "shdigi/radios/k4/K4RoutePlan.hpp"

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
  const shdigi::k4::RouteSnapshot snapshot{
      .frequencyAHz = 14'074'000, .frequencyBHz = 7'074'000,
      .modeA = 6, .modeB = 2, .split = false, .complete = true};
  const shdigi::TxRouteIntent subRoute{
      .radio = "k4", .receiver = "sub", .vfoOrSlice = "B",
      .dialFrequencyHz = 14'080'000, .audioFrequencyHz = 1500,
      .mode = shdigi::DigitalMode::ft4};
  const auto routePlan = shdigi::k4::buildRoutePlan(snapshot, subRoute);
  require(routePlan.succeeded() &&
              routePlan.prepareCommands == std::vector<std::string>{
                  "FB00014080000;", "MD$6;", "FT1;"} &&
              routePlan.confirmationQueries == std::vector<std::string>{
                  "FB;", "MD$;", "FT;"},
          "Sub route preparation must tune B, select DATA, and enable split");
  require(routePlan.restoreCommands == std::vector<std::string>{
              "FB00007074000;", "MD$2;", "FT0;"},
          "route restoration must reproduce the exact prior K4 state");
  auto prepared = snapshot;
  prepared.frequencyBHz = 14'080'000;
  prepared.modeB = 6;
  prepared.split = true;
  require(shdigi::k4::routeMatches(prepared, subRoute),
          "matching telemetry must confirm the intended route");
  require(shdigi::k4::isRouteOnlyCatCommand("FB00014080000;") &&
              !shdigi::k4::isRouteOnlyCatCommand("TQ1;") &&
              !shdigi::k4::isRouteOnlyCatCommand("TX;"),
          "route CAT allowlist must reject every PTT spelling");
  const auto radio = shdigi::k4::DiscoveryCodec::decode(
      " k4:1:192.168.1.44:12345\r\n", "192.168.1.44");
  require(radio && radio->serialNumber == "12345" &&
              radio->displayName() == "1 #12345",
          "valid K4 discovery response must parse");
  require(!shdigi::k4::DiscoveryCodec::decode("not-a-k4", "127.0.0.1"),
          "unrelated discovery traffic must be ignored");

  const shdigi::k4::Bytes firstPayload{0, 0, 0, 'F', 'A', ';'};
  const shdigi::k4::Bytes audioPayload{1, 1, 7, 3, 0xd0, 0x02, 0};
  const auto firstFrame = shdigi::k4::FrameCodec::encode(firstPayload);
  const auto secondFrame = shdigi::k4::FrameCodec::encode(audioPayload);
  shdigi::k4::FrameCodec frames;
  frames.append(std::span(firstFrame).first(5));
  require(frames.takeFrames().empty(), "fragmented header must wait");
  shdigi::k4::Bytes remainder(firstFrame.begin() + 5, firstFrame.end());
  remainder.insert(remainder.end(), secondFrame.begin(), secondFrame.end());
  frames.append(remainder);
  const auto decoded = frames.takeFrames();
  require(decoded.size() == 2 && decoded[0] == firstPayload &&
              decoded[1] == audioPayload,
          "fragmented and coalesced frames must preserve payloads");

  shdigi::k4::FrameCodec recovery;
  shdigi::k4::Bytes garbage{9, 8, 7};
  garbage.insert(garbage.end(), firstFrame.begin(), firstFrame.end());
  recovery.append(garbage);
  require(recovery.takeFrames().size() == 1,
          "parser must recover after leading garbage");

  shdigi::k4::CatCodec cat;
  cat.append("FA00014074000;SM005;TB005ABCDE;");
  const auto responses = cat.takeResponses();
  require(responses.size() == 3 && responses[2] == "TB005ABCDE;",
          "CAT codec must preserve length-aware text containing terminators");
  const auto token = shdigi::k4::CatCodec::decodeToken(responses[0]);
  require(token && token->command == "FA" && token->value == "00014074000",
          "CAT token must separate command and value");
  const auto subMode = shdigi::k4::CatCodec::decodeToken("MD$6;");
  require(subMode && subMode->command == "MD$" && subMode->value == "6",
          "Sub/B suffix must remain part of the command");
  const auto autoRef = shdigi::k4::CatCodec::decodeToken("#AR1;");
  require(autoRef && autoRef->command == "#AR" && autoRef->value == "1",
          "short extended K4 commands must retain their documented width");

  const std::string validHash(96, 'a');
  require(shdigi::k4::SessionProtocol::validAuthenticationHash(validHash),
          "lowercase SHA-384 hex must be accepted");
  require(!shdigi::k4::SessionProtocol::validAuthenticationHash(
              std::string(96, 'A')),
          "authentication hash must use normalized lowercase hex");
  const auto catFrame = shdigi::k4::SessionProtocol::encodeCat("PING;");
  require(!catFrame.empty(), "terminated CAT command must frame");
  require(shdigi::k4::SessionProtocol::encodeCat("TX").empty(),
          "unterminated CAT command must be rejected");

  std::cout << "shdigi_k4_protocol_tests: PASS\n";
  return EXIT_SUCCESS;
}
