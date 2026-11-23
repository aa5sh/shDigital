// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/CwKeying.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace shdigi {
namespace {

struct Code { std::string_view symbol; std::string_view morse; };

constexpr std::array<Code, 51> kCodes{{
    {"A", ".-"}, {"B", "-..."}, {"C", "-.-."}, {"D", "-.."}, {"E", "."}, {"F", "..-."},
    {"G", "--."}, {"H", "...."}, {"I", ".."}, {"J", ".---"}, {"K", "-.-"}, {"L", ".-.."},
    {"M", "--"}, {"N", "-."}, {"O", "---"}, {"P", ".--."}, {"Q", "--.-"}, {"R", ".-."},
    {"S", "..."}, {"T", "-"}, {"U", "..-"}, {"V", "...-"}, {"W", ".--"}, {"X", "-..-"},
    {"Y", "-.--"}, {"Z", "--.."}, {"0", "-----"}, {"1", ".----"}, {"2", "..---"},
    {"3", "...--"}, {"4", "....-"}, {"5", "....."}, {"6", "-...."}, {"7", "--..."},
    {"8", "---.."}, {"9", "----."}, {".", ".-.-.-"}, {",", "--..--"}, {"?", "..--.."},
    {"/", "-..-."}, {"-", "-....-"}, {"=", "-...-"}, {"+", ".-.-."}, {"'", ".----."},
    {":", "---..."}, {"<AR>", ".-.-."}, {"<SK>", "...-.-"}, {"<BT>", "-...-"},
    {"<KN>", "-.--."}, {"<AS>", ".-..."}, {"(", "-.--."}}};

std::string_view morseFor(const std::string_view symbol) {
  for (const auto& code : kCodes)
    if (code.symbol == symbol) return code.morse;
  return {};
}

// Splits normalized text into symbols: single characters, prosigns, spaces.
std::vector<std::string> symbols(const std::string_view text) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < text.size();) {
    if (text[i] == '<') {
      const auto close = text.find('>', i);
      if (close != std::string_view::npos) {
        out.emplace_back(text.substr(i, close - i + 1));
        i = close + 1;
        continue;
      }
    }
    out.emplace_back(1, text[i]);
    ++i;
  }
  return out;
}

double symbolUnits(const std::string& symbol) {
  if (symbol == " ") return 4.0;  // word gap 7 = 3 after the letter + 4
  const auto morse = morseFor(symbol);
  double units = 0.0;
  for (const char element : morse) units += (element == '-' ? 3.0 : 1.0) + 1.0;
  return units + 2.0;  // the last element gap becomes a 3-unit letter gap
}

std::string encodeSymbol(const std::string& symbol, const CwKeyerDialect dialect) {
  if (symbol.size() == 1 || symbol == " ") {
    // Characters with special meaning to a keyer are not passed through.
    if (dialect == CwKeyerDialect::elecraftK4 && symbol == "(") return "(";
    if (dialect == CwKeyerDialect::yaesuMemory &&
        (symbol == "=" || symbol == "+" || symbol == "'" || symbol == ":" || symbol == "("))
      return {};
    return symbol;
  }
  const std::string name = symbol.substr(1, symbol.size() - 2);
  switch (dialect) {
    case CwKeyerDialect::elecraftK4:
      // K4 Programmer's Reference: ( = KN, + = AR, = = BT, % = AS, * = SK.
      if (name == "AR") return "+";
      if (name == "SK") return "*";
      if (name == "BT") return "=";
      if (name == "KN") return "(";
      if (name == "AS") return "%";
      return {};
    case CwKeyerDialect::icomCiv:
      // Icom CI-V joins the next two letters with "^" to form a prosign.
      return "^" + name;
    case CwKeyerDialect::yaesuMemory:
      return name;  // no prosign syntax in keyer memory; send the letters
  }
  return {};
}

}  // namespace

CwKeyerLimits cwKeyerLimits(const CwKeyerDialect dialect) {
  switch (dialect) {
    case CwKeyerDialect::elecraftK4: return {60, 8, 100, true};
    case CwKeyerDialect::icomCiv: return {30, 6, 48, false};
    case CwKeyerDialect::yaesuMemory: return {50, 4, 60, false};
  }
  return {};
}

std::string normalizeCwText(const std::string_view text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(text[i])));
    if (c == '<') {
      const auto close = text.find('>', i);
      if (close != std::string_view::npos && close - i == 3) {
        std::string prosign = "<";
        for (std::size_t j = i + 1; j < close; ++j)
          prosign += static_cast<char>(std::toupper(static_cast<unsigned char>(text[j])));
        prosign += '>';
        if (!morseFor(prosign).empty()) out += prosign;
        i = close;  // unknown prosigns are dropped whole
      }
      continue;
    }
    if (std::isspace(static_cast<unsigned char>(c))) {
      if (!out.empty() && out.back() != ' ') out += ' ';
      continue;
    }
    if (!morseFor(std::string(1, c)).empty()) out += c;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

bool cwTextAllowed(const CwKeyerDialect dialect, const std::string_view encoded) {
  if (encoded.empty() || encoded.size() > cwKeyerLimits(dialect).maxChunk) return false;
  std::string_view extra;
  switch (dialect) {
    case CwKeyerDialect::elecraftK4: extra = " .,?/-=+':(*%"; break;
    case CwKeyerDialect::icomCiv: extra = " .,?/-=+':(^"; break;
    case CwKeyerDialect::yaesuMemory: extra = " .,?/-"; break;
  }
  for (const char c : encoded) {
    const bool alnum = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (!alnum && extra.find(c) == std::string_view::npos) return false;
  }
  return true;
}

double cwDurationSeconds(const std::string_view normalized, const int wpm) {
  double units = 0.0;
  for (const auto& symbol : symbols(normalized)) units += symbolUnits(symbol);
  units += 4.0;
  return units * 1.2 / std::max(1, wpm);
}

std::vector<CwChunk> prepareCwChunks(const std::string_view normalized,
                                     const CwKeyerDialect dialect, const int wpm) {
  const auto limits = cwKeyerLimits(dialect);
  const int speed = std::clamp(wpm, limits.minWpm, limits.maxWpm);
  std::vector<CwChunk> chunks;
  std::string encoded;
  double units = 0.0;
  std::size_t lastSpace = std::string::npos;  // in encoded
  double unitsAtSpace = 0.0;
  const auto flush = [&](std::size_t length, double chunkUnits) {
    std::string piece = encoded.substr(0, length);
    while (!piece.empty() && piece.back() == ' ') piece.pop_back();
    if (!piece.empty()) chunks.push_back({piece, chunkUnits * 1.2 / speed});
    encoded.erase(0, length);
    while (!encoded.empty() && encoded.front() == ' ') encoded.erase(0, 1);
    units -= chunkUnits;
    lastSpace = std::string::npos;
  };
  for (const auto& symbol : symbols(normalized)) {
    const auto piece = encodeSymbol(symbol, dialect);
    if (piece.empty()) continue;
    if (encoded.size() + piece.size() > limits.maxChunk) {
      if (lastSpace != std::string::npos) flush(lastSpace + 1, unitsAtSpace);
      else flush(encoded.size(), units);
      if (symbol == " ") continue;
    }
    encoded += piece;
    units += symbolUnits(symbol);
    if (symbol == " ") {
      lastSpace = encoded.size() - 1;
      unitsAtSpace = units;
    }
  }
  flush(encoded.size(), units + 4.0);
  return chunks;
}

}  // namespace shdigi
