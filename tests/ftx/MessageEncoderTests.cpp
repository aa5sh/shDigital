// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/ftx/MessageEncoder.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {
void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

std::string toneString(const std::vector<std::uint8_t>& tones) {
  std::string result;
  result.reserve(tones.size());
  for (const auto tone : tones) result.push_back(static_cast<char>('0' + tone));
  return result;
}

struct Vector {
  std::string_view message;
  std::string_view ft8;
  std::string_view ft4;
};

constexpr Vector vectors[]{{
    "CQ AA5SH EM40",
    "3140652000000001061111312405074033123140652413557007061626354075614100343140652",
    "0132103311233031311303032000111311023121300003120223200311103323222310023323032230132311232333121303201"},
   {"N1SK AA5SH +09",
    "3140652035606300561111312417467035663140652062643764337106262277242644323140652",
    "0132100000222131331303032000111311023033010103101202130212231110332310101222332123212333311131011213201"},
   {"N1SK AA5SH R+09",
    "3140652035606300561111312427467036073140652374325204161312117173316562123140652",
    "0132100000222131331303032000111311023333010103103312221330310123322310323202103020222223133120200113201"},
   {"N1SK AA5SH RRR",
    "3140652035606300561111312417455533543140652154444452711753616534327651643140652",
    "0132100000222131331303032000111311023033013333121311032301201012202310223311210021331023102130133003201"},
   {"N1SK AA5SH RR73",
    "3140652035606300561111312417426335423140652103313430322777042152132165103140652",
    "0132100000222131331303032000111311023033030213101022003330031032032310112310003203223132211030320133201"},
   {"N1SK AA5SH 73",
    "3140652035606300561111312417456026543140652004046442643120657045603367353140652",
    "0132100000222131331303032000111311023033013203002311102321212002212310302123120130232011221310301333201"}};
}  // namespace

int main() {
  for (const auto& vector : vectors) {
    const auto ft8 = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8,
                                                vector.message);
    require(ft8.succeeded() && toneString(ft8.tones) == vector.ft8,
            "FT8 tones must match the Xojo golden vectors");
    const auto ft4 = shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft4,
                                                vector.message);
    require(ft4.succeeded() && toneString(ft4.tones) == vector.ft4,
            "FT4 tones must match the Xojo golden vectors");
  }
  require(!shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8,
                                      "BAD MESSAGE").succeeded(),
          "unsupported messages must fail closed");
  for (const auto mode : {shdigi::DigitalMode::ft8, shdigi::DigitalMode::ft4}) {
    for (const auto message : {"", "   ", "\t\n"}) {
      const auto empty = shdigi::ftx::encodeMessage(mode, message);
      require(!empty.succeeded() && !empty.error.empty() && empty.tones.empty(),
              "empty messages must fail encoding before payload authorization");
    }
  }
  std::cout << "shdigi_ftx_message_tests: PASS\n";
  return EXIT_SUCCESS;
}
