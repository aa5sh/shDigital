// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/MacroExpander.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace shdigi {
namespace {

std::string upper(std::string_view text) {
  std::string out(text);
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

std::string trimmed(std::string_view text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  const auto last = text.find_last_not_of(" \t\r\n");
  return std::string(text.substr(first, last - first + 1));
}

}  // namespace

std::string formatSerial(const int serial) {
  char buffer[16];
  std::snprintf(buffer, sizeof buffer, "%03d", std::max(0, serial));
  return buffer;
}

std::string cutNumbers(const std::string_view digits) {
  std::string out(digits);
  for (char& c : out) {
    if (c == '0') c = 'T';
    else if (c == '9') c = 'N';
  }
  return out;
}

MacroExpansion expandMacro(const std::string_view macro, const MacroContext& context) {
  MacroExpansion result;
  std::string out;
  std::size_t i = 0;
  const auto value = [&](const std::string& token) -> std::pair<bool, std::string> {
    if (token == "MYCALL") return {true, context.myCall};
    if (token == "MYGRID") return {true, context.myGrid};
    if (token == "MYNAME") return {true, context.myName};
    if (token == "CALL") return {true, context.call};
    if (token == "NAME") return {true, context.name};
    if (token == "RST") return {true, context.reportSent};
    if (token == "RSTR") return {true, context.reportReceived};
    if (token == "EXCH") return {true, context.exchangeReceived};
    if (token == "NR") return {true, formatSerial(context.serial)};
    if (token == "CUTNR") return {true, cutNumbers(formatSerial(context.serial))};
    return {false, {}};
  };
  while (i < macro.size()) {
    if (macro[i] == '{') {
      const auto close = macro.find('}', i + 1);
      if (close != std::string_view::npos) {
        const auto token = upper(trimmed(macro.substr(i + 1, close - i - 1)));
        i = close + 1;
        if (token == "LOG") {
          result.logQso = true;
          continue;
        }
        const auto [known, text] = value(token);
        if (!known) result.unknown.push_back(token);
        else if (trimmed(text).empty()) result.missing.push_back(token);
        else out += upper(trimmed(text));
        continue;
      }
    }
    out += static_cast<char>(std::toupper(static_cast<unsigned char>(macro[i])));
    ++i;
  }
  // Collapse runs of whitespace left by removed tokens.
  std::string collapsed;
  for (const char c : out) {
    const bool space = std::isspace(static_cast<unsigned char>(c)) != 0;
    if (space && (collapsed.empty() || collapsed.back() == ' ')) continue;
    collapsed += space ? ' ' : c;
  }
  while (!collapsed.empty() && collapsed.back() == ' ') collapsed.pop_back();
  result.text = std::move(collapsed);
  return result;
}

}  // namespace shdigi
