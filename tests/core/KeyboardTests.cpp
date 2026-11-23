// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/CwKeying.hpp"
#include "shdigi/core/MacroExpander.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void require(const bool condition, const std::string& message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

void macroTests() {
  shdigi::MacroContext context{.myCall = "aa5sh", .myGrid = "EM13", .myName = "Mike",
                               .call = "k1abc", .name = "Bob", .reportSent = "599",
                               .reportReceived = "", .exchangeReceived = "", .serial = 7};
  auto expansion = shdigi::expandMacro("cq cq de {MYCALL} {mycall} k", context);
  require(expansion.ok() && expansion.text == "CQ CQ DE AA5SH AA5SH K", "CQ macro: " + expansion.text);

  expansion = shdigi::expandMacro("{CALL} TU {RST} {NR} {cutnr} {LOG}", context);
  require(expansion.ok() && expansion.logQso, "log token is recognised");
  require(expansion.text == "K1ABC TU 599 007 TT7", "serial and cut numbers: " + expansion.text);

  context.serial = 1090;
  require(shdigi::expandMacro("{NR} {CUTNR}", context).text == "1090 1TNT", "four-digit serial");

  expansion = shdigi::expandMacro("{CALL} UR {RSTR} {BOGUS}", context);
  require(!expansion.ok(), "missing and unknown tokens block sending");
  require(expansion.missing.size() == 1 && expansion.missing[0] == "RSTR", "missing token reported");
  require(expansion.unknown.size() == 1 && expansion.unknown[0] == "BOGUS", "unknown token reported");

  context.call.clear();
  expansion = shdigi::expandMacro("{CALL} DE {MYCALL} <KN>", context);
  require(!expansion.ok() && expansion.missing[0] == "CALL", "reply needs a captured call");
  require(shdigi::expandMacro("  QRZ?   DE {MYCALL}  ", context).text == "QRZ? DE AA5SH", "spaces collapse");
}

void cwTests() {
  using shdigi::CwKeyerDialect;
  require(shdigi::normalizeCwText("cq de aa5sh <ar> <xx> # tu  <sk>") == "CQ DE AA5SH <AR> TU <SK>",
          "normalize: " + shdigi::normalizeCwText("cq de aa5sh <ar> <xx> # tu  <sk>"));
  // PARIS is 50 units: one word at 20 WPM takes 3 s including its word gap.
  require(std::abs(shdigi::cwDurationSeconds("PARIS", 20) - 3.0) < 1e-9, "PARIS timing");

  auto k4 = shdigi::prepareCwChunks("CQ DE AA5SH <AR>", CwKeyerDialect::elecraftK4, 20);
  require(k4.size() == 1 && k4[0].encoded == "CQ DE AA5SH +", "K4 prosign: " + k4[0].encoded);
  auto icom = shdigi::prepareCwChunks("TU <SK>", CwKeyerDialect::icomCiv, 20);
  require(icom.size() == 1 && icom[0].encoded == "TU ^SK", "Icom prosign: " + icom[0].encoded);
  auto yaesu = shdigi::prepareCwChunks("UR 599 <BT> NAME", CwKeyerDialect::yaesuMemory, 20);
  require(yaesu.size() == 1 && yaesu[0].encoded == "UR 599 BT NAME", "Yaesu prosign: " + yaesu[0].encoded);

  const std::string text = shdigi::normalizeCwText(
      "CQ CQ CQ DE AA5SH AA5SH AA5SH PSE K CQ CQ CQ DE AA5SH AA5SH AA5SH PSE K");
  for (const auto dialect : {CwKeyerDialect::elecraftK4, CwKeyerDialect::icomCiv, CwKeyerDialect::yaesuMemory}) {
    const auto limits = shdigi::cwKeyerLimits(dialect);
    const auto chunks = shdigi::prepareCwChunks(text, dialect, 25);
    std::string joined;
    double seconds = 0.0;
    for (const auto& chunk : chunks) {
      require(chunk.encoded.size() <= limits.maxChunk, "chunk within the radio limit");
      require(chunk.encoded.front() != ' ' && chunk.encoded.back() != ' ', "chunks are trimmed");
      joined += (joined.empty() ? "" : " ") + chunk.encoded;
      seconds += chunk.seconds;
    }
    require(joined == text, "chunks split only at spaces: " + joined);
    require(std::abs(seconds - shdigi::cwDurationSeconds(text, 25)) < 0.01, "chunk timing adds up");
  }
  for (const auto dialect : {CwKeyerDialect::elecraftK4, CwKeyerDialect::icomCiv, CwKeyerDialect::yaesuMemory})
    for (const auto& chunk : shdigi::prepareCwChunks(shdigi::normalizeCwText("cq de aa5sh 5nn tu <ar> <sk> <bt> <kn> ?/.,-"),
                                                     dialect, 20))
      require(shdigi::cwTextAllowed(dialect, chunk.encoded), "prepared chunks are allowed: " + chunk.encoded);
  require(!shdigi::cwTextAllowed(CwKeyerDialect::elecraftK4, "CQ;MD6"), "a CAT terminator is refused");
  require(!shdigi::cwTextAllowed(CwKeyerDialect::elecraftK4, "TEST @"), "the K4 abort character is refused");
  require(!shdigi::cwTextAllowed(CwKeyerDialect::elecraftK4, "<TX"), "K4 TX TEST characters are refused");
  require(!shdigi::cwTextAllowed(CwKeyerDialect::icomCiv, std::string(31, 'E')), "Icom length limit");
  require(!shdigi::cwTextAllowed(CwKeyerDialect::yaesuMemory, "cq"), "lower case is refused");
  // Speeds are clamped to the radio's keyer range.
  const auto fast = shdigi::prepareCwChunks("E", CwKeyerDialect::icomCiv, 80);
  require(std::abs(fast[0].seconds - shdigi::cwDurationSeconds("E", 48)) < 1e-9, "Icom speed clamp");
  // A word longer than a chunk is split hard.
  const auto long_ = shdigi::prepareCwChunks(std::string(70, 'E'), CwKeyerDialect::icomCiv, 20);
  require(long_.size() == 3 && long_[0].encoded.size() == 30, "hard split of long words");
}

}  // namespace

int main() {
  macroTests();
  cwTests();
  std::cout << "keyboard mode tests passed\n";
  return EXIT_SUCCESS;
}
