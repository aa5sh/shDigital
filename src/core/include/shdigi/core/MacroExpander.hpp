// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace shdigi {

// Values available to CW/RTTY macros. Empty strings are "not set".
struct MacroContext {
  std::string myCall;
  std::string myGrid;
  std::string myName;
  std::string call;          // the other station
  std::string name;          // the other operator's name
  std::string reportSent;    // e.g. 599
  std::string reportReceived;
  std::string exchangeReceived;
  int serial{1};             // our next serial number
};

struct MacroExpansion {
  std::string text;                    // ready to send, upper case
  bool logQso{false};                  // {LOG}: log the contact after sending
  std::vector<std::string> missing;    // tokens whose value is not set
  std::vector<std::string> unknown;    // {WORDS} that are not tokens

  [[nodiscard]] bool ok() const noexcept { return missing.empty() && unknown.empty(); }
};

// Tokens: {MYCALL} {MYGRID} {MYNAME} {CALL} {NAME} {RST} {RSTR} {EXCH}
// {NR} (serial, 3 digits) {CUTNR} (serial with CW cut numbers: 0->T, 9->N)
// {LOG} (log after sending; removed from the text). Prosigns such as <AR>,
// <SK>, <BT>, <KN> pass through for the keyer to encode.
[[nodiscard]] MacroExpansion expandMacro(std::string_view macro, const MacroContext& context);

// Serial number as sent: at least three digits.
[[nodiscard]] std::string formatSerial(int serial);
// CW cut numbers for serials: 0 -> T, 9 -> N.
[[nodiscard]] std::string cutNumbers(std::string_view digits);

}  // namespace shdigi
