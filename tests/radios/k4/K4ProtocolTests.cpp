// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4CatCodec.hpp"
#include "shdigi/radios/k4/K4Adapter.hpp"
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
  {
    // RTTY through KY: no prosign or control characters; EOT only last.
    require(shdigi::k4::rttyTextAllowed("CQ DE AA5SH 599 TU?/-.,'") &&
                shdigi::k4::rttyTextAllowed("TU 73|") && !shdigi::k4::rttyTextAllowed("") &&
                !shdigi::k4::rttyTextAllowed("A|B") && !shdigi::k4::rttyTextAllowed("SK*") &&
                !shdigi::k4::rttyTextAllowed("KN(") && !shdigi::k4::rttyTextAllowed("@") &&
                !shdigi::k4::rttyTextAllowed("cq") && !shdigi::k4::rttyTextAllowed(std::string(61, 'E')),
            "K4 RTTY text must be upper case ITA2 without keyer specials");
    const auto tones = shdigi::k4::tonesFromMenuDefinition("FSK Mark-Tone,LIST,915,1275,1445,1615,1785,2125,2295,2415,DEF 0");
    require(tones.size() == 8 && tones.front() == 915 && tones.back() == 2415,
            "menu definition tones are the 300-3000 Hz numbers it lists");
    require(shdigi::k4::markToneFromMenu(2125, {}) == 2125 &&
                shdigi::k4::markToneFromMenu(5, tones) == 2125 &&
                !shdigi::k4::markToneFromMenu(5, {}) && !shdigi::k4::markToneFromMenu(9, tones),
            "mark tone is hertz, or an index into the listed tones, or unknown");
  }
  const auto& adapter = shdigi::k4::adapterDescriptor();
  require(adapter.id() == "elecraft.k4" &&
              adapter.displayName() == "Elecraft K4" &&
              adapter.capabilities().hasReceiver("main") &&
              adapter.capabilities().hasReceiver("sub") &&
              adapter.capabilities().independentReceiverTuning &&
              adapter.capabilities().networkRxAudio &&
              adapter.capabilities().networkTxAudio &&
              adapter.capabilities().meters,
          "K4 adapter must publish its stable identity and capabilities");
  require(shdigi::k4::frequencyCommand('A', 14'074'000) ==
              "FA00014074000;" &&
              shdigi::k4::frequencyCommand('B', 7'047'500) ==
              "FB00007047500;" &&
              shdigi::k4::frequencyCommand('X', 14'074'000).empty(),
          "frequency command formatting and VFO validation");
  const shdigi::k4::RouteSnapshot snapshot{
      .mainFrequencyHz = 14'074'000, .subFrequencyHz = 7'074'000,
      .mainMode = 6, .subMode = 2, .split = false, .complete = true};
  const shdigi::TxRouteIntent subRoute{
      .radio = "k4", .receiver = "sub", .vfoOrSlice = "B",
      .dialFrequencyHz = 14'080'000, .audioFrequencyHz = 1500,
      .mode = shdigi::DigitalMode::ft4};
  const auto routePlan = adapter.buildRoutePlan(snapshot, subRoute);
  require(routePlan.succeeded() &&
              routePlan.prepareCommands == std::vector<std::string>{
                  "FB00014080000;", "MD$6;", "DT$0;", "FT1;"} &&
              routePlan.confirmationQueries == std::vector<std::string>{
                  "FB;", "MD$;", "FT;"},
          "Sub route preparation must tune B, select DATA, and enable split");
  require(routePlan.restoreCommands == std::vector<std::string>{
              "FB00007074000;", "MD$2;", "FT0;"},
          "route restoration must reproduce the exact prior K4 state");
  auto prepared = snapshot;
  prepared.subFrequencyHz = 14'080'000;
  prepared.subMode = 6;
  prepared.split = true;
  require(adapter.routeMatches(prepared, subRoute),
          "matching telemetry must confirm the intended route");
  const shdigi::TxRouteIntent mainRoute{
      .radio = "k4", .receiver = "main", .vfoOrSlice = "A",
      .dialFrequencyHz = 14'074'000, .audioFrequencyHz = 1200,
      .mode = shdigi::DigitalMode::ft8};
  const auto mainRoutePlan = adapter.buildRoutePlan(prepared, mainRoute);
  require(mainRoutePlan.succeeded() &&
              mainRoutePlan.prepareCommands ==
                  std::vector<std::string>{"FT0;"} &&
              mainRoutePlan.confirmationQueries ==
                  std::vector<std::string>{"FA;", "MD;", "FT;"},
          "switching from Sub to Main must disable split and confirm VFO A");
  const auto tuneMain = adapter.tuneReceiver("main", 14'074'000);
  const auto tuneSub = adapter.tuneReceiver("sub", 7'074'000);
  require(tuneMain.succeeded() &&
              tuneMain.commands ==
                  std::vector<std::string>{"FA00014074000;", "MD6;", "DT0;"} &&
              tuneMain.confirmationQueries ==
                  std::vector<std::string>{"FA;", "MD;", "DT;"} &&
              tuneSub.succeeded() &&
              tuneSub.commands ==
                  std::vector<std::string>{"FB00007074000;", "MD$6;", "DT$0;"} &&
              !adapter.tuneReceiver("missing", 14'074'000).succeeded(),
          "adapter receiver tuning must hide K4 VFO command details");
  const auto tuneCw = adapter.tuneReceiver("main", 7'030'000, false);
  const auto tuneCwSub = adapter.tuneReceiver("sub", 7'030'000, false);
  require(tuneCw.commands == std::vector<std::string>{"FA00007030000;"} &&
              tuneCw.confirmationQueries == std::vector<std::string>{"FA;"} &&
              tuneCwSub.commands == std::vector<std::string>{"FB00007030000;"},
          "CW/RTTY tuning must leave the K4 mode alone");
  require(shdigi::k4::isRouteOnlyCatCommand("FB00014080000;") &&
              shdigi::k4::isRouteOnlyCatCommand("DT0;") &&
              !shdigi::k4::isRouteOnlyCatCommand("DT2;") &&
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
  const auto subMeter = shdigi::k4::CatCodec::decodeToken("SM$27;");
  require(subMeter && subMeter->command == "SM$" &&
              subMeter->value == "27",
          "Sub S-meter suffix and reading must parse independently");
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
  {
    // PAN: 27-byte header, receiver at 4, centre int64 LE at 11, span kHz
    // int32 LE at 19, then one byte per bin with dBm = byte - 162.
    shdigi::k4::Bytes pan(27 + 1024, 0);
    pan[0] = 2;
    pan[4] = 1;
    const std::uint64_t centre = 14'030'000;
    for (int i = 0; i < 8; ++i) pan[11 + i] = static_cast<std::uint8_t>(centre >> (8 * i));
    pan[19] = 48;
    pan[27] = 62;
    pan[27 + 1023] = 102;
    const auto frame = shdigi::k4::SessionProtocol::decodePanadapter(pan);
    require(frame && !frame->main && frame->lowHz == 14'006'000 &&
                frame->highHz == 14'054'000 && frame->levelsDb.size() == 1024 &&
                frame->levelsDb.front() == -100.0F && frame->levelsDb.back() == -60.0F,
            "K4 PAN must decode receiver, sweep edges and dBm bins");
    pan[0] = 3;
    require(!shdigi::k4::SessionProtocol::decodePanadapter(pan),
            "Only PAN payloads decode as the panadapter");
    pan[0] = 2;
    pan[19] = 0;
    require(!shdigi::k4::SessionProtocol::decodePanadapter(pan),
            "A PAN payload without a span must be ignored");
    const auto startup = shdigi::k4::SessionProtocol::startupCommands();
    require(!startup.empty() && startup.front() == "RDY;",
            "The K4 streams PAN only after RDY");
  }
  return EXIT_SUCCESS;
}
