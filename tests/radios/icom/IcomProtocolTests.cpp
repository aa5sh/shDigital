// SPDX-License-Identifier: Apache-2.0
#include "shdigi/radios/icom/IcomCivCodec.hpp"
#include "shdigi/radios/icom/IcomNetworkPacketCodec.hpp"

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

  const auto frequencyQuery = CivCodec::frequencyQuery(
      shdigi::icom::ic705Address);
  require(frequencyQuery ==
              Bytes{0xfe, 0xfe, 0xa4, 0xe0, 0x03, 0xfd},
          "IC-705 frequency query must have the correct CI-V addresses");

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

  std::cout << "shdigi_icom_protocol_tests: PASS\n";
  return EXIT_SUCCESS;
}
