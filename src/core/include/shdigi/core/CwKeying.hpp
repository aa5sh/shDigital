// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace shdigi {

// How a radio's CAT interface accepts CW text.
enum class CwKeyerDialect {
  elecraftK4,   // "KY text;", 60 characters, the radio buffers further text
  icomCiv,      // CI-V 0x17, 30 characters per command
  yaesuMemory,  // FTX-1: write keyer memory with KM, play it with KY
};

struct CwKeyerLimits {
  std::size_t maxChunk{30};
  int minWpm{6};
  int maxWpm{48};
  // The radio queues text sent while it is still keying earlier text.
  bool radioBuffers{false};
};

[[nodiscard]] CwKeyerLimits cwKeyerLimits(CwKeyerDialect dialect);

struct CwChunk {
  std::string encoded;   // text in the radio's own keyer syntax
  double seconds{0.0};   // estimated sending time at the requested speed
};

// Upper-cases text, keeps the characters a CW keyer can send, recognises
// the prosigns <AR> <SK> <BT> <KN> <AS>, and collapses spaces. Characters
// without a Morse code are dropped.
[[nodiscard]] std::string normalizeCwText(std::string_view text);

// Splits normalized text into chunks for one radio command each, preferring
// word boundaries, and estimates each chunk's duration (PARIS timing).
[[nodiscard]] std::vector<CwChunk> prepareCwChunks(std::string_view normalized,
                                                   CwKeyerDialect dialect, int wpm);

// Whether encoded text is safe to hand to the radio's keyer command: within
// the chunk limit and free of command terminators or control characters.
[[nodiscard]] bool cwTextAllowed(CwKeyerDialect dialect, std::string_view encoded);

// Sending time of normalized text in seconds, including a trailing word gap.
[[nodiscard]] double cwDurationSeconds(std::string_view normalized, int wpm);

}  // namespace shdigi
