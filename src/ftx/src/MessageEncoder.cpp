// SPDX-License-Identifier: GPL-3.0-or-later
// The FT8/FT4 protocol, LDPC generator rows and scramble vector are from WSJT-X,
// Copyright (C) Joe Taylor, K1JT, and the WSJT Development Group. See NOTICE.
#include "shdigi/ftx/MessageEncoder.hpp"

#include "shdigi/core/HoundProtocol.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <sstream>

namespace shdigi::ftx {
namespace {
constexpr std::uint64_t tokenCount = 2'063'592;
constexpr std::uint64_t hash22Count = 4'194'304;
constexpr int maxGrid4 = 32'400;
constexpr std::string_view letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
constexpr std::string_view lettersAndDigits = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
constexpr std::string_view digits = "0123456789";
constexpr std::string_view scramble =
    "01001010010111101000100110110100101100001000101001111001010101011011111000101";

constexpr std::array<std::string_view, 83> generatorRows{{
    "8329ce11bf31eaf509f27fc", "761c264e25c259335493132", "dc265902fb277c6410a1bdc",
    "1b3f417858cd2dd33ec7f62", "09fda4fee04195fd034783a", "077cccc11b8873ed5c3d48a",
    "29b62afe3ca036f4fe1a9da", "6054faf5f35d96d3b0c8c3e", "e20798e4310eed27884ae90",
    "775c9c08e80e26ddae56318", "b0b811028c2bf997213487c", "18a0c9231fc60adf5c5ea32",
    "76471e8302a0721e01b12b8", "ffbccb80ca8341fafb47b2e", "66a72a158f9325a2bf67170",
    "c4243689fe85b1c51363a18", "0dff739414d1a1b34b1c270", "15b48830636c8b99894972e",
    "29a89c0d3de81d665489b0e", "4f126f37fa51cbe61bd6b94", "99c47239d0d97d3c84e0940",
    "1919b75119765621bb4f1e8", "09db12d731faee0b86df6b8", "488fc33df43fbdeea4eafb4",
    "827423ee40b675f756eb5fe", "abe197c484cb74757144a9a", "2b500e4bc0ec5a6d2bdbdd0",
    "c474aa53d70218761669360", "8eba1a13db3390bd6718cec", "753844673a27782cc42012e",
    "06ff83a145c37035a5c1268", "3b37417858cc2dd33ec3f62", "9a4a5a28ee17ca9c324842c",
    "bc29f465309c977e89610a4", "2663ae6ddf8b5ce2bb29488", "46f231efe457034c1814418",
    "3fb2ce85abe9b0c72e06fbe", "de87481f282c153971a0a2e", "fcd7ccf23c69fa99bba1412",
    "f0261447e9490ca8e474cec", "4410115818196f95cdd7012", "088fc31df4bfbde2a4eafb4",
    "b8fef1b6307729fb0a078c0", "5afea7acccb77bbc9d99a90", "49a7016ac653f65ecdc9076",
    "1944d085be4e7da8d6cc7d0", "251f62adc4032f0ee714002", "56471f8702a0721e00b12b8",
    "2b8e4923f2dd51e2d537fa0", "6b550a40a66f4755de95c26", "a18ad28d4e27fe92a4f6c84",
    "10c2e586388cb82a3d80758", "ef34a41817ee02133db2eb0", "7e9c0c54325a9c15836e000",
    "3693e572d1fde4cdf079e86", "bfb2cec5abe1b0c72e07fbe", "7ee18230c583cccc57d4b08",
    "a066cb2fedafc9f52664126", "bb23725abc47cc5f4cc4cd2", "ded9dba3bee40c59b5609b4",
    "d9a7016ac653e6decdc9036", "9ad46aed5f707f280ab5fc4", "e5921c77822587316d7d3c2",
    "4f14da8242a8b86dca73352", "8b8b507ad467d4441df770e", "22831c9cf1169467ad04b68",
    "213b838fe2ae54c38ee7180", "5d926b6dd71f085181a4e12", "66ab79d4b29ee6e69509e56",
    "958148682d748a38dd68baa", "b8ce020cf069c32a723ab14", "f4331d6d461607e95752746",
    "6da23ba424b9596133cf9c8", "a636bcbc7b30c5fbeae67fe", "5cb0d86a07df654a9089a20",
    "f11f106848780fc9ecdd80a", "1fbb5364fb8d2c9d730d5ba", "fcb86bc70a50c9d02a5d034",
    "a534433029eac15f322e34c", "c989d9c7c3d3b8c55d75130", "7bb38b2f0186d46643ae962",
    "2644ebadeb44b9467d1f42c", "608cc857594bfbb55d69600"}};

void appendBits(std::vector<std::uint8_t>& bits, const std::uint64_t value,
                const int width) {
  for (int shift = width - 1; shift >= 0; --shift)
    bits.push_back(static_cast<std::uint8_t>((value >> shift) & 1U));
}

std::string normalize(const std::string_view input) {
  std::string result;
  bool pendingSpace = false;
  for (const unsigned char character : input) {
    if (std::isspace(character)) {
      pendingSpace = !result.empty();
    } else {
      if (pendingSpace) result.push_back(' ');
      result.push_back(static_cast<char>(std::toupper(character)));
      pendingSpace = false;
    }
  }
  return result;
}

std::vector<std::string> words(const std::string& message) {
  std::istringstream input(message);
  std::vector<std::string> result;
  for (std::string word; input >> word;) result.push_back(std::move(word));
  return result;
}

std::string baseCall(std::string call, int& suffix, int& type) {
  suffix = 0;
  type = 1;
  if (call.ends_with("/P")) {
    suffix = 1;
    type = 2;
    call.resize(call.size() - 2);
  } else if (call.ends_with("/R")) {
    suffix = 1;
    call.resize(call.size() - 2);
  } else if (const auto slash = call.find('/'); slash != std::string::npos) {
    const auto left = call.substr(0, slash);
    const auto right = call.substr(slash + 1);
    call = left.size() > right.size() ? left : right;
  }
  return call;
}

// Calls a standard (type 1) message can carry: a base call, optionally with
// /P or /R. Other compound calls (HC1MD/2, KH6/W1ABC) go hashed or in type 4.
bool isStandardCall(const std::string& call) {
  if (call.find('/') != std::string::npos && !call.ends_with("/P") && !call.ends_with("/R"))
    return false;
  int suffix = 0;
  int type = 0;
  const auto base = baseCall(call, suffix, type);
  if (base.size() < 3 || base.size() > 6) return false;
  std::size_t area = std::string::npos;
  for (std::size_t index = base.size(); index-- > 1;)
    if (std::isdigit(static_cast<unsigned char>(base[index]))) {
      area = index;
      break;
    }
  if (area != 1 && area != 2) return false;
  bool letterBefore = false;
  for (std::size_t index = 0; index < area; ++index)
    letterBefore |= std::isalpha(static_cast<unsigned char>(base[index])) != 0;
  if (!letterBefore) return false;
  const auto suffixLength = base.size() - area - 1;
  return suffixLength >= 1 && suffixLength <= 3 &&
      std::all_of(base.begin() + static_cast<std::ptrdiff_t>(area + 1),
                  base.end(), [](const unsigned char value) {
                    return std::isupper(value) != 0;
                  });
}

std::uint64_t packCall28(const std::string& input, int& suffix, int& type,
                         std::string& error) {
  suffix = 0;
  type = 1;
  if (input == "DE") return 0;
  if (input == "QRZ") return 1;
  if (input == "CQ") return 2;
  // Directed CQ: "CQ 123" (a QSY frequency) or "CQ FD" (1-4 letters).
  if (input.starts_with("CQ ") && input.size() > 3) {
    const auto modifier = input.substr(3);
    if (modifier.size() == 3 && std::ranges::all_of(modifier, [](unsigned char c) { return std::isdigit(c); }))
      return 3 + std::stoul(modifier);
    if (modifier.size() <= 4 && std::ranges::all_of(modifier, [](unsigned char c) { return c >= 'A' && c <= 'Z'; })) {
      std::uint64_t value = 0;
      for (const char c : modifier) value = value * 27 + static_cast<std::uint64_t>(c - 'A' + 1);
      return 1003 + value;
    }
    error = "CQ modifier must be 3 digits or 1-4 letters: " + input;
    return 0;
  }
  // <CALL>: the 22-bit hash of any call, as WSJT-X sends a compound call.
  if (input.size() > 2 && input.front() == '<' && input.back() == '>') {
    const auto hash = ft8CallHash(input.substr(1, input.size() - 2), 22);
    if (!hash || input == "<...>") {
      error = "Callsign cannot be hashed: " + input;
      return 0;
    }
    return tokenCount + *hash;
  }
  if (!isStandardCall(input)) {
    error = "Only standard callsigns are enabled in this guarded encoder stage.";
    return 0;
  }
  auto call = baseCall(input, suffix, type);
  std::size_t area = std::string::npos;
  for (std::size_t index = call.size(); index-- > 1;)
    if (std::isdigit(static_cast<unsigned char>(call[index]))) {
      area = index;
      break;
    }
  std::string canonical;
  if (area == 1) canonical = " " + (call + "     ").substr(0, 5);
  else canonical = (call + "      ").substr(0, 6);
  const std::string first = " " + std::string(lettersAndDigits);
  const std::string trailing = " " + std::string(letters);
  const auto i1 = first.find(canonical[0]);
  const auto i2 = lettersAndDigits.find(canonical[1]);
  const auto i3 = digits.find(canonical[2]);
  const auto i4 = trailing.find(canonical[3]);
  const auto i5 = trailing.find(canonical[4]);
  const auto i6 = trailing.find(canonical[5]);
  if (i1 == std::string::npos || i2 == std::string::npos ||
      i3 == std::string::npos || i4 == std::string::npos ||
      i5 == std::string::npos || i6 == std::string::npos) {
    error = "Callsign cannot be packed: " + input;
    return 0;
  }
  const std::uint64_t packed = 36ULL * 10 * 27 * 27 * 27 * i1 +
      10ULL * 27 * 27 * 27 * i2 + 27ULL * 27 * 27 * i3 +
      27ULL * 27 * i4 + 27ULL * i5 + i6;
  return packed + tokenCount + hash22Count;
}

bool isGrid4(const std::string& value) {
  return value.size() == 4 && value[0] >= 'A' && value[0] <= 'R' &&
      value[1] >= 'A' && value[1] <= 'R' &&
      std::isdigit(static_cast<unsigned char>(value[2])) &&
      std::isdigit(static_cast<unsigned char>(value[3]));
}

bool isCqModifier(const std::string& word) {
  const bool alphabetic = word.size() >= 1 && word.size() <= 4 &&
      std::ranges::all_of(word, [](unsigned char c) { return c >= 'A' && c <= 'Z'; });
  const bool number = word.size() == 3 &&
      std::ranges::all_of(word, [](unsigned char c) { return std::isdigit(c); });
  return alphabetic || number;
}

bool packStandard77(const std::string& message, std::vector<std::uint8_t>& bits,
                    std::string& error) {
  auto fields = words(message);
  // "CQ FD K1ABC FN42": the modifier travels with CQ in the first call field.
  if (fields.size() >= 3 && fields[0] == "CQ" && isCqModifier(fields[1]) &&
      (fields.size() == 4 || !isGrid4(fields[2]))) {
    fields[0] += " " + fields[1];
    fields.erase(fields.begin() + 1);
  }
  if (fields.size() < 2 || fields.size() > 4) {
    error = "A standard message needs two callsigns and an optional exchange.";
    return false;
  }
  int suffix1 = 0, suffix2 = 0, type1 = 1, type2 = 1;
  const auto call1 = packCall28(fields[0], suffix1, type1, error);
  if (!error.empty()) return false;
  const auto call2 = packCall28(fields[1], suffix2, type2, error);
  if (!error.empty()) return false;
  int reply = 0;
  int exchange = maxGrid4 + 1;
  if (fields.size() > 2) {
    const auto& last = fields.back();
    if (isGrid4(last)) {
      if (fields.size() == 4) {
        if (fields[2] != "R") {
          error = "Only R may precede a grid locator.";
          return false;
        }
        reply = 1;
      }
      exchange = (last[0] - 'A') * 1800 + (last[1] - 'A') * 100 +
                 (last[2] - '0') * 10 + last[3] - '0';
    } else if (last == "RRR") exchange = maxGrid4 + 2;
    else if (last == "RR73") exchange = maxGrid4 + 3;
    else if (last == "73") exchange = maxGrid4 + 4;
    else {
      auto report = last;
      if (report.starts_with("R+") || report.starts_with("R-")) {
        reply = 1;
        report.erase(0, 1);
      }
      if (report.size() < 2 || (report[0] != '+' && report[0] != '-')) {
        error = "Exchange must be a grid, report, R-report, RRR, RR73, or 73.";
        return false;
      }
      int magnitude = 0;
      const auto parsed = std::from_chars(report.data() + 1,
                                          report.data() + report.size(), magnitude);
      const int valueSign = report[0] == '-' ? -1 : 1;
      int value = valueSign * magnitude;
      if (parsed.ec != std::errc{} || parsed.ptr != report.data() + report.size() ||
          value < -50 || value > 49) {
        error = "Exchange must be a grid, report, R-report, RRR, RR73, or 73.";
        return false;
      }
      if (value <= -31) value += 101;
      exchange = maxGrid4 + value + 35;
    }
  }
  appendBits(bits, call1, 28);
  appendBits(bits, suffix1, 1);
  appendBits(bits, call2, 28);
  appendBits(bits, suffix2, 1);
  appendBits(bits, reply, 1);
  appendBits(bits, exchange, 15);
  appendBits(bits, type1 == 2 || type2 == 2 ? 2 : 1, 3);
  return bits.size() == 77;
}

// ARRL Field Day (type 0.3/0.4) and RTTY Roundup (type 3) exchanges, laid
// out as the decoder unpacks them (and as WSJT-X packs them):
//   Field Day:     c28 c28 R1 n4 k3 S7 n3 i3   "K1ABC W9XYZ [R] 6A WI"
//   RTTY Roundup:  t1 c28 c28 R1 r3 s13 i3     "[TU;] K1ABC W9XYZ [R] 579 WI"
// Returns false with no error when the message is not one of these.
constexpr std::array<std::string_view, 85> arrlSections{{
    "", "AB", "AK", "AL", "AR", "AZ", "BC", "CO", "CT", "DE",
    "EB", "EMA", "ENY", "EPA", "EWA", "GA", "GTA", "IA", "ID",
    "IL", "IN", "KS", "KY", "LA", "LAX", "MAR", "MB", "MDC",
    "ME", "MI", "MN", "MO", "MS", "MT", "NC", "ND", "NE", "NFL",
    "NH", "NL", "NLI", "NM", "NNJ", "NNY", "NT", "NTX", "NV",
    "OH", "OK", "ONE", "ONN", "ONS", "OR", "ORG", "PAC", "PR",
    "QC", "RI", "SB", "SC", "SCV", "SD", "SDG", "SF", "SFL",
    "SJV", "SK", "SNJ", "STX", "SV", "TN", "UT", "VA", "VI",
    "VT", "WCF", "WI", "WMA", "WNY", "WPA", "WTX", "WV", "WWA",
    "WY", "DX"}};
constexpr std::array<std::string_view, 66> roundupStates{{
    "", "AL", "AK", "AZ", "AR", "CA", "CO", "CT", "DE", "FL",
    "GA", "HI", "ID", "IL", "IN", "IA", "KS", "KY", "LA", "ME",
    "MD", "MA", "MI", "MN", "MS", "MO", "MT", "NE", "NV", "NH",
    "NJ", "NM", "NY", "NC", "ND", "OH", "OK", "OR", "PA", "RI",
    "SC", "SD", "TN", "TX", "UT", "VT", "VA", "WA", "WV", "WI",
    "WY", "NB", "NS", "QC", "ON", "MB", "SK", "AB", "BC", "NWT",
    "NF", "LB", "NU", "YT", "PEI", "DC"}};

template <std::size_t N>
int indexOf(const std::array<std::string_view, N>& table, const std::string& value) {
  for (std::size_t index = 1; index < N; ++index)
    if (table[index] == value) return static_cast<int>(index);
  return 0;
}

bool packContest77(const std::string& message, std::vector<std::uint8_t>& bits,
                   std::string& error) {
  auto fields = words(message);
  bool thankYou = false;
  if (!fields.empty() && fields[0] == "TU;") {
    thankYou = true;
    fields.erase(fields.begin());
  }
  bool roger = false;
  if (fields.size() == 5 && fields[2] == "R") {
    roger = true;
    fields.erase(fields.begin() + 2);
  }
  if (fields.size() != 4) return false;
  const auto& first = fields[2];
  const auto& second = fields[3];
  const bool contestCalls = (isStandardCall(fields[0]) || fields[0].front() == '<') &&
                            (isStandardCall(fields[1]) || fields[1].front() == '<') &&
                            fields[0].find('/') == std::string::npos && fields[1].find('/') == std::string::npos;
  // Field Day: transmitter count (1-32) and class letter A-F, then section.
  if (!thankYou && first.size() >= 2 && first.size() <= 3 && first.back() >= 'A' && first.back() <= 'F' &&
      std::all_of(first.begin(), first.end() - 1, [](unsigned char c) { return std::isdigit(c); })) {
    const int transmitters = std::stoi(first.substr(0, first.size() - 1));
    const int section = indexOf(arrlSections, second);
    if (!contestCalls || transmitters < 1 || transmitters > 32 || section == 0) {
      error = "Field Day exchange must be 1-32 transmitters, class A-F and an ARRL/RAC section.";
      return false;
    }
    int suffix = 0, type = 0;
    const auto call1 = packCall28(fields[0], suffix, type, error);
    if (!error.empty()) return false;
    const auto call2 = packCall28(fields[1], suffix, type, error);
    if (!error.empty()) return false;
    bits.clear();
    appendBits(bits, call1, 28);
    appendBits(bits, call2, 28);
    appendBits(bits, roger ? 1 : 0, 1);
    appendBits(bits, static_cast<std::uint64_t>(transmitters <= 16 ? transmitters - 1 : transmitters - 17), 4);
    appendBits(bits, static_cast<std::uint64_t>(first.back() - 'A'), 3);
    appendBits(bits, static_cast<std::uint64_t>(section), 7);
    appendBits(bits, transmitters <= 16 ? 3 : 4, 3);
    appendBits(bits, 0, 3);
    return bits.size() == 77;
  }
  // RTTY Roundup: 5x9 report, then a state/province or a serial number.
  if (first.size() == 3 && first[0] == '5' && first[1] >= '2' && first[1] <= '9' && first[2] == '9') {
    int exchange = 0;
    if (!second.empty() && second.size() <= 4 &&
        std::ranges::all_of(second, [](unsigned char c) { return std::isdigit(c); }))
      exchange = std::stoi(second);
    else if (const int state = indexOf(roundupStates, second)) exchange = 8000 + state;
    if (!contestCalls || exchange < 1 || exchange > 8065) {
      error = "RTTY Roundup exchange must be a 5x9 report and a state, province or serial number.";
      return false;
    }
    int suffix = 0, type = 0;
    const auto call1 = packCall28(fields[0], suffix, type, error);
    if (!error.empty()) return false;
    const auto call2 = packCall28(fields[1], suffix, type, error);
    if (!error.empty()) return false;
    bits.clear();
    appendBits(bits, thankYou ? 1 : 0, 1);
    appendBits(bits, call1, 28);
    appendBits(bits, call2, 28);
    appendBits(bits, roger ? 1 : 0, 1);
    appendBits(bits, static_cast<std::uint64_t>(first[1] - '2'), 3);
    appendBits(bits, static_cast<std::uint64_t>(exchange), 13);
    appendBits(bits, 3, 3);
    return bits.size() == 77;
  }
  return false;
}

// Type 4: one call in full (up to 11 characters, e.g. a compound call) and
// the other hashed, with an optional RRR/RR73/73; or CQ with a compound call.
// Layout as WSJT-X pack77_4: h12 c58 flip r2 cq i3.
bool packNonstandard77(const std::string& message, std::vector<std::uint8_t>& bits,
                       std::string& error) {
  const auto fields = words(message);
  if (fields.size() < 2 || fields.size() > 3) return false;
  const auto hashed = [](const std::string& word) {
    return word.size() > 2 && word.front() == '<' && word.back() == '>';
  };
  const bool cq = fields[0] == "CQ";
  if (!cq && hashed(fields[0]) == hashed(fields[1])) return false;
  int flip = 0;
  std::string full, other;
  if (cq) {
    if (fields.size() != 2 || hashed(fields[1])) return false;
    full = fields[1];
  } else if (hashed(fields[0])) {
    other = fields[0].substr(1, fields[0].size() - 2);
    full = fields[1];
  } else {
    flip = 1;
    full = fields[0];
    other = fields[1].substr(1, fields[1].size() - 2);
  }
  int nrpt = 0;
  if (fields.size() == 3 && !cq) {
    if (fields[2] == "RRR") nrpt = 1;
    else if (fields[2] == "RR73") nrpt = 2;
    else if (fields[2] == "73") nrpt = 3;
    else return false;
  }
  constexpr std::string_view alphabet = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/";
  if (full.empty() || full.size() > 11 ||
      full.find_first_not_of(alphabet.substr(1)) != std::string::npos) return false;
  const auto hash12 = cq ? std::optional<std::uint32_t>{0} : ft8CallHash(other, 12);
  if (!hash12 || other == "...") return false;
  std::uint64_t n58 = 0;
  const auto padded = std::string(11 - full.size(), ' ') + full;  // right-aligned
  for (const char c : padded) n58 = n58 * 38 + alphabet.find(c);
  bits.clear();
  appendBits(bits, *hash12, 12);
  appendBits(bits, n58, 58);
  appendBits(bits, flip, 1);
  appendBits(bits, nrpt, 2);
  appendBits(bits, cq ? 1 : 0, 1);
  appendBits(bits, 4, 3);
  error.clear();
  return bits.size() == 77;
}

std::uint16_t crc14(const std::vector<std::uint8_t>& bits) {
  std::uint16_t value = 0;
  auto push = [&value](const std::uint8_t bit) {
    const auto top = static_cast<std::uint16_t>(value >> 13);
    value = static_cast<std::uint16_t>(((value & 0x1fffU) << 1) | bit);
    if (top) value ^= 0x2757U;
  };
  for (const auto bit : bits) push(bit);
  for (int index = 0; index < 19; ++index) push(0);
  return value;
}

std::vector<std::uint8_t> codeword(std::vector<std::uint8_t> bits,
                                   const bool ft4) {
  if (ft4)
    for (std::size_t index = 0; index < bits.size(); ++index)
      bits[index] ^= static_cast<std::uint8_t>(scramble[index] - '0');
  const auto crc = crc14(bits);
  appendBits(bits, crc, 14);
  std::vector<std::uint8_t> result = bits;
  for (const auto row : generatorRows) {
    std::uint8_t parity = 0;
    std::size_t column = 0;
    for (std::size_t hex = 0; hex < row.size(); ++hex) {
      const auto character = row[hex];
      const int nibble = character <= '9' ? character - '0' : character - 'a' + 10;
      const int count = hex == 22 ? 3 : 4;
      for (int bit = 3; bit >= 4 - count; --bit, ++column)
        if ((nibble & (1 << bit)) != 0) parity ^= bits[column];
    }
    result.push_back(parity);
  }
  return result;
}

std::vector<std::uint8_t> makeTones(const DigitalMode mode,
                                    const std::vector<std::uint8_t>& code) {
  std::vector<std::uint8_t> result;
  if (mode == DigitalMode::ft8) {
    constexpr std::array<std::uint8_t, 8> gray{0, 1, 3, 2, 5, 6, 4, 7};
    std::vector<std::uint8_t> data;
    for (std::size_t bit = 0; bit < 174; bit += 3)
      data.push_back(gray[4 * code[bit] + 2 * code[bit + 1] + code[bit + 2]]);
    constexpr std::array<std::uint8_t, 7> sync{3, 1, 4, 0, 6, 5, 2};
    result.insert(result.end(), sync.begin(), sync.end());
    result.insert(result.end(), data.begin(), data.begin() + 29);
    result.insert(result.end(), sync.begin(), sync.end());
    result.insert(result.end(), data.begin() + 29, data.end());
    result.insert(result.end(), sync.begin(), sync.end());
  } else {
    constexpr std::array<std::uint8_t, 4> gray{0, 1, 3, 2};
    std::vector<std::uint8_t> data;
    for (std::size_t bit = 0; bit < 174; bit += 2)
      data.push_back(gray[2 * code[bit] + code[bit + 1]]);
    constexpr std::array<std::array<std::uint8_t, 4>, 4> sync{{
        {{0, 1, 3, 2}}, {{1, 0, 2, 3}}, {{2, 3, 1, 0}}, {{3, 2, 0, 1}}}};
    for (std::size_t section = 0; section < 3; ++section) {
      result.insert(result.end(), sync[section].begin(), sync[section].end());
      result.insert(result.end(), data.begin() + section * 29,
                    data.begin() + (section + 1) * 29);
    }
    result.insert(result.end(), sync[3].begin(), sync[3].end());
  }
  return result;
}
}  // namespace

EncodedMessage encodeMessage(const DigitalMode mode,
                             const std::string_view message) {
  EncodedMessage result{.normalizedMessage = normalize(message),
                        .tones = {},
                        .error = {}};
  std::vector<std::uint8_t> packed;
  if (result.normalizedMessage.empty()) {
    result.error = "Select a nonempty transmit message.";
    return result;
  }
  if (!packContest77(result.normalizedMessage, packed, result.error)) {
    if (!result.error.empty()) return result;
    if (!packStandard77(result.normalizedMessage, packed, result.error) &&
        !packNonstandard77(result.normalizedMessage, packed, result.error)) return result;
  }
  result.payload = packed;
  result.tones = makeTones(mode, codeword(std::move(packed),
                                          isFt4Family(mode)));
  if (result.tones.size() != (isFt4Family(mode) ? 103U : 79U)) {
    result.tones.clear();
    result.payload.clear();
    result.error = "Native tone generation failed.";
  }
  return result;
}

}  // namespace shdigi::ftx
