// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomCivCodec.hpp"
#include "shdigi/radios/icom/IcomNetworkPacketCodec.hpp"

#include <algorithm>
#include <array>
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
  using shdigi::icom::Bytes;
  using shdigi::icom::CivCodec;
  using shdigi::icom::NetworkPacketCodec;
  require(CivCodec::ic705Swr(48) == 1.5 && CivCodec::ic705Swr(80) == 2.0 &&
              CivCodec::ic705Swr(100) == 2.5 && CivCodec::ic705Swr(255) == 6.0,
          "SWR must interpolate IC-705 calibration points");
  require(CivCodec::ic705AlcFraction(0) == 0 && CivCodec::ic705AlcFraction(120) == 1.0 &&
              CivCodec::ic705ForwardPowerWatts(143) == 5.0 &&
              CivCodec::ic705ForwardPowerWatts(213) == 10.0,
          "ALC and forward power must use independent IC-705 meter scales");
  require(!CivCodec::ic705Swr(-1) && !CivCodec::ic705AlcFraction(256) &&
              !CivCodec::ic705ForwardPowerWatts(256), "invalid meter values must be rejected");
  require(CivCodec::ic705ConfiguredPowerWatts(0) == 0.0 &&
              CivCodec::ic705ConfiguredPowerWatts(127) == 5.0 &&
              CivCodec::ic705ConfiguredPowerWatts(128) == 5.0 &&
              CivCodec::ic705ConfiguredPowerWatts(129) == 5.1 &&
              CivCodec::ic705ConfiguredPowerWatts(255) == 10.0,
          "IC-705 power must use its fixed 10 W scale and displayed percent quantization");
  require(!CivCodec::ic705ConfiguredPowerWatts(-1) &&
              !CivCodec::ic705ConfiguredPowerWatts(256),
          "invalid power levels must not produce watts");
  require(CivCodec::configuredPowerQuery(0xa4) == Bytes{0xfe,0xfe,0xa4,0xe0,0x14,0x0a,0xfd},
          "configured power query must contain no setter value");
  require(CivCodec::dataInputQuery(0xa6) == Bytes{0xfe,0xfe,0xa6,0xe0,0x1a,0x05,0x01,0x19,0xfd},
          "IC-705 DATA input query must use its model-specific menu address");

  std::array<std::int16_t, NetworkPacketCodec::transmitSamplesPerPacket> pcm{};
  pcm[0] = -32768; pcm[1] = -1; pcm[2] = 32767; pcm[3] = 0x1234;
  const auto audio = NetworkPacketCodec::transmitAudioPacket(
      pcm, 0xabcd, 0xffff, 0x12345678, 0x90abcdef);
  const Bytes audioHeader{0xf8, 0x01, 0, 0, 0, 0, 0xcd, 0xab,
      0x78, 0x56, 0x34, 0x12, 0xef, 0xcd, 0xab, 0x90,
      0x80, 0, 0xff, 0xff, 0, 0, 0x01, 0xe0};
  require(audio.size() == 504 &&
              Bytes(audio.begin(), audio.begin() + 24) == audioHeader,
          "TX audio header must preserve mixed endian sequences, IDs and length");
  require(Bytes(audio.begin() + 24, audio.begin() + 32) ==
              Bytes{0, 0x80, 0xff, 0xff, 0xff, 0x7f, 0x34, 0x12},
          "TX LPCM must encode signed sample extremes in little endian order");
  require(std::all_of(audio.begin() + 32, audio.end(), [](auto b) { return b == 0; }),
          "TX silence must remain zero throughout the payload");
  require(NetworkPacketCodec::transmitAudioPacket({}, 0, 0, 1, 2).empty() &&
              NetworkPacketCodec::transmitAudioPacket(
                  std::span(pcm).first(239), 0, 0, 1, 2).empty(),
          "TX encoder must reject empty and incomplete audio frames");
  const std::array<std::int16_t, 241> oversizedPcm{};
  require(NetworkPacketCodec::transmitAudioPacket(oversizedPcm, 0, 0, 1, 2).empty(),
          "TX encoder must reject oversized frames instead of truncating audio");
  require(NetworkPacketCodec::bigEndian16(
              NetworkPacketCodec::transmitAudioPacket(pcm, 0, 0, 1, 2), 18) == 0,
          "TX audio sequence must support rollover to zero");

  const Bytes ft8Frequency{0x00, 0x40, 0x07, 0x14, 0x00};
  require(CivCodec::encodeFrequency(14'074'000) == ft8Frequency,
          "14.074 MHz must use the documented CI-V BCD representation");
  require(CivCodec::decodeFrequency(ft8Frequency) == 14'074'000,
          "CI-V frequency BCD must round trip");
  require(!CivCodec::decodeFrequency(Bytes{0x0a, 0x00}),
          "non-decimal frequency BCD must be rejected");
  require(CivCodec::decodeMeterValue(Bytes{0x02, 0x55}) == 255,
          "meter BCD 02 55 must decode to 255");
  require(!CivCodec::decodeMeterValue(Bytes{0x02, 0x56}) &&
              !CivCodec::decodeMeterValue(Bytes{0x0a, 0x00}),
          "out-of-range and non-decimal meter values must be rejected");

  require(CivCodec::ic705SignalDbAboveS9(0) == -54.0 &&
              CivCodec::ic705SignalDbAboveS9(10) == -48.0 &&
              CivCodec::ic705SignalDbAboveS9(60) == -24.0 &&
              CivCodec::ic705SignalDbAboveS9(90) == -12.0 &&
              CivCodec::ic705SignalDbAboveS9(120) == 0.0 &&
              CivCodec::ic705SignalDbAboveS9(241) == 64.0,
          "IC-705 calibration must map raw 90 to S7 and raw 120 to S9");
  require(CivCodec::ic705SignalDbAboveS9(75) == -18.0 &&
              CivCodec::ic705SignalDbAboveS9(255) == 64.0 &&
              !CivCodec::ic705SignalDbAboveS9(-1) &&
              !CivCodec::ic705SignalDbAboveS9(256),
          "IC-705 meter calibration must interpolate, saturate, and reject invalid input");
  for (int raw = 1; raw <= 255; ++raw)
    require(*CivCodec::ic705SignalDbAboveS9(raw) >= *CivCodec::ic705SignalDbAboveS9(raw - 1),
            "IC-705 signal calibration must be monotonic");

  const auto frequencyQuery = CivCodec::frequencyQuery(
      shdigi::icom::ic705Address);
  require(frequencyQuery ==
              Bytes{0xfe, 0xfe, 0xa4, 0xe0, 0x03, 0xfd},
          "IC-705 frequency query must have the correct CI-V addresses");

  require(CivCodec::transmitStateQuery(shdigi::icom::ic705Address) ==
              Bytes{0xfe, 0xfe, 0xa4, 0xe0, 0x1c, 0x00, 0xfd},
          "PTT polling must only query state, never set PTT");
  require(CivCodec::splitQuery(shdigi::icom::ic705Address) ==
              Bytes{0xfe, 0xfe, 0xa4, 0xe0, 0x0f, 0xfd},
          "split polling must only query state");

  CivCodec fragmented;
  const Bytes noiseAndFragment{0x91, 0xfe, 0xfe, 0xe0};
  fragmented.append(noiseAndFragment);
  require(!fragmented.takeFrame(), "a fragmented CI-V frame must wait");
  const Bytes remainderAndSecond{
      0xa4, 0x03, 0x00, 0x40, 0x07, 0x14, 0x00, 0xfd,
      0xfe, 0xfe, 0xe0, 0xa4, 0x15, 0x02, 0x02, 0x55, 0xfd};
  fragmented.append(remainderAndSecond);
  const auto first = fragmented.takeFrame();
  const auto second = fragmented.takeFrame();
  require(first && first->destination == 0xe0 && first->source == 0xa4 &&
              first->command == 0x03 && first->data == ft8Frequency,
          "parser must recover from noise and join fragmented CI-V data");
  require(second && second->command == 0x15 &&
              second->data == Bytes{0x02, 0x02, 0x55} &&
              !fragmented.takeFrame(),
          "parser must return multiple coalesced CI-V frames in order");

  const auto control = NetworkPacketCodec::controlPacket(
      3, 0x1234, 0x78563412, 0xefcdab90);
  require(control.size() == NetworkPacketCodec::controlPacketSize &&
              control[0] == 0x10 && control[4] == 0x03 &&
              control[6] == 0x34 && control[7] == 0x12 &&
              NetworkPacketCodec::littleEndian32(control, 8) == 0x78563412 &&
              NetworkPacketCodec::littleEndian32(control, 12) == 0xefcdab90,
          "control packet header fields must use Icom little endian order");
  require(NetworkPacketCodec::obfuscateCredential("A") == Bytes{0x5e},
          "credential transform must match the Xojo golden vector");

  const auto login = NetworkPacketCodec::loginPacket(
      "user", "pass", "shDigital", 7, 0x1234, 0x5678,
      0x11223344, 0x55667788);
  require(login.size() == NetworkPacketCodec::loginPacketSize &&
              NetworkPacketCodec::littleEndian32(login, 0) == 128 &&
              NetworkPacketCodec::littleEndian16(login, 6) == 7 &&
              NetworkPacketCodec::bigEndian16(login, 22) == 0x1234 &&
              NetworkPacketCodec::littleEndian16(login, 26) == 0x5678 &&
              login[96] == 's' && login[104] == 'l',
          "login packet size, sequences, and client name must be stable");

  const std::array<std::uint8_t, 16> identity{
      0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const auto stream = NetworkPacketCodec::receiveStreamRequest(
      "user", "IC-705", identity, 8, 0x2345, 0x6789, 0x10203040,
      50002, 50003, 0x11223344, 0x55667788);
  require(stream.size() == NetworkPacketCodec::streamRequestPacketSize &&
              stream[112] == 1 && stream[113] == 0 &&
              stream[114] == NetworkPacketCodec::lpcm16Codec &&
              stream[115] == 0,
          "stream request must enable receive and hard-disable transmit");
  require(NetworkPacketCodec::bigEndian16(stream, 22) == 0x2345 &&
              NetworkPacketCodec::littleEndian16(stream, 26) == 0x6789 &&
              NetworkPacketCodec::littleEndian32(stream, 28) == 0x10203040,
          "stream authentication fields must use their documented byte order");
  require(stream[116] == 0x00 && stream[117] == 0x00 &&
              stream[118] == 0x2e && stream[119] == 0xe0 &&
              stream[120] == 0 && stream[121] == 0 &&
              stream[122] == 0 && stream[123] == 0 &&
              NetworkPacketCodec::bigEndian16(stream, 126) == 50002 &&
              NetworkPacketCodec::bigEndian16(stream, 130) == 50003,
          "RX must request 12 kHz and advertised local ports while TX stays zero");
  require(NetworkPacketCodec::receiveStreamRequest(
              "user", "IC-705", std::array<std::uint8_t, 15>{},
              0, 0, 0, 0, 50002, 50003, 0, 0).empty(),
          "stream request must reject a malformed radio identity");
  auto expectedTxStream = stream;
  expectedTxStream[113] = 1;
  expectedTxStream[115] = NetworkPacketCodec::lpcm16Codec;
  expectedTxStream[122] = 0x2e;
  expectedTxStream[123] = 0xe0;
  expectedTxStream[135] = 150;
  require(NetworkPacketCodec::transmitStreamRequest(
              "user", "IC-705", identity, 8, 0x2345, 0x6789, 0x10203040,
              50002, 50003, 0x11223344, 0x55667788) == expectedTxStream,
          "TX negotiation must request 12 kHz LPCM while preserving RX and authentication");
  require(NetworkPacketCodec::transmitStreamRequest(
              "user", "IC-705", std::array<std::uint8_t, 15>{},
              0, 0, 0, 0, 50002, 50003, 0, 0).empty(),
          "TX negotiation must reject malformed radio identity");

  std::cout << "shdigi_icom_protocol_tests: PASS\n";
  {
    // Scope waveform (27 00): WLAN sends one message; USB splits it in 11.
    shdigi::icom::ScopeAssembler scope;
    const auto frequency = CivCodec::encodeFrequency(14'030'000);
    const auto halfSpan = CivCodec::encodeFrequency(25'000);
    Bytes wlan{0x00, 0x00, 0x01, 0x01, 0x00};
    wlan.insert(wlan.end(), frequency.begin(), frequency.end());
    wlan.insert(wlan.end(), halfSpan.begin(), halfSpan.end());
    wlan.push_back(0x00);
    for (int i = 0; i < 475; ++i) wlan.push_back(static_cast<std::uint8_t>(i % 161));
    const shdigi::icom::CivFrame whole{.destination = 0xe0, .source = 0xa4,
                                       .command = 0x27, .data = wlan};
    const auto frame = scope.accept(whole);
    require(frame && frame->main && frame->lowHz == 14'005'000 &&
                frame->highHz == 14'055'000 && frame->levelsDb.size() == 475 &&
                frame->levelsDb[160] == 160.0F,
            "IC-705 WLAN scope data must decode as one centre-mode sweep");

    const auto low = CivCodec::encodeFrequency(14'000'000);
    const auto high = CivCodec::encodeFrequency(14'100'000);
    Bytes first{0x00, 0x00, 0x01, 0x11, 0x01};
    first.insert(first.end(), low.begin(), low.end());
    first.insert(first.end(), high.begin(), high.end());
    first.push_back(0x00);
    require(!scope.accept({0xe0, 0xa4, 0x27, first}),
            "The first USB division carries only the header");
    std::optional<shdigi::RadioPanadapterFrame> assembled;
    for (int division = 2; division <= 11; ++division) {
      Bytes part{0x00, 0x00, static_cast<std::uint8_t>(((division / 10) << 4) | (division % 10)), 0x11};
      part.insert(part.end(), division == 11 ? 25 : 50, 40);
      assembled = scope.accept({0xe0, 0xa4, 0x27, part});
      require(division == 11 || !assembled, "A sweep completes only with its last division");
    }
    require(assembled && assembled->lowHz == 14'000'000 && assembled->highHz == 14'100'000 &&
                assembled->levelsDb.size() == 475,
            "IC-705 USB scope divisions must reassemble into a fixed-mode sweep");

    Bytes outOfRange = wlan;
    outOfRange[15] = 0x01;
    outOfRange.resize(16);
    require(!scope.accept({0xe0, 0xa4, 0x27, outOfRange}),
            "Out-of-range scope data has no waveform");
    Bytes skipped{0x00, 0x00, 0x03, 0x11, 40, 40};
    require(!scope.accept({0xe0, 0xa4, 0x27, skipped}),
            "A division without its header must be ignored");
  }
  return EXIT_SUCCESS;
}
