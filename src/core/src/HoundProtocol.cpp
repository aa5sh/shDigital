// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/HoundProtocol.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace shdigi {
namespace {
constexpr std::string_view alphabet = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/";
constexpr std::int64_t lifetime = 300'000'000'000LL;
// Stable native decoder ABI flag values; verified by codec fixtures.
constexpr unsigned call1Hashed = 1, call2Hashed = 2, hasReport = 64,
                   thirdHashed = 512;
std::string plain(std::string call) {
  if (call.size() > 2 && call.front() == '<' && call.back() == '>')
    call = call.substr(1, call.size() - 2);
  return call;
}
}  // namespace
std::optional<std::uint32_t> ft8CallHash(std::string_view call,
                                         unsigned width) {
  if ((width != 10 && width != 12 && width != 22) || call.empty() ||
      call.size() > 11)
    return std::nullopt;
  std::uint64_t value = 0;
  for (unsigned i = 0; i < 11; ++i) {
    const auto index = alphabet.find(i < call.size() ? call[i] : ' ');
    if (index == std::string_view::npos) return std::nullopt;
    value = value * 38 + index;
  }
  return static_cast<std::uint32_t>((value * 47'055'833'459ULL) >>
                                    (64 - width));
}
bool houndStandardCall(std::string_view call) {
  if (call.size() < 3 || call.size() > 6) return false;
  const auto digit = call.find_last_of("0123456789");
  if ((digit != 1 && digit != 2) || call.size() - digit - 1 < 1 ||
      call.size() - digit - 1 > 3)
    return false;
  bool letter = false;
  for (std::size_t i = 0; i < call.size(); ++i) {
    const bool alpha = call[i] >= 'A' && call[i] <= 'Z';
    if (i < digit) {
      letter |= alpha;
      if (!alpha && (call[i] < '0' || call[i] > '9')) return false;
    }
    if (i > digit && !alpha) return false;
  }
  return letter;
}
std::optional<std::string> houndFoxBase(std::string_view call) {
  if (houndStandardCall(call)) return std::string(call);
  const auto slash = call.find('/');
  if (call.size() > 11 || slash == std::string_view::npos ||
      call.find('/', slash + 1) != std::string_view::npos || slash == 0 ||
      slash + 1 == call.size() || !ft8CallHash(call, 10))
    return std::nullopt;
  const auto left = call.substr(0, slash), right = call.substr(slash + 1);
  if (houndStandardCall(left) == houndStandardCall(right)) return std::nullopt;
  return std::string(houndStandardCall(left) ? left : right);
}
std::string houndReport(int db) {
  char value[8];
  db = std::clamp(db, -50, 49);
  std::snprintf(value, sizeof(value), "%c%02d", db < 0 ? '-' : '+',
                std::abs(db));
  return value;
}
void HoundCallbook::learn(std::string call, std::int64_t slot) {
  call = plain(std::move(call));
  if (anyCall_ ? !ft8CallHash(call, 22) || call.find_first_of("0123456789") == std::string::npos
               : !houndFoxBase(call))
    return;
  std::erase_if(entries_,
                [slot](const Entry& e) { return slot - e.slot > lifetime; });
  for (auto& e : entries_)
    if (e.call == call) {
      e.slot = std::max(e.slot, slot);
      return;
    }
  if (entries_.size() == 256) entries_.erase(entries_.begin());
  entries_.push_back({std::move(call), slot});
}
std::optional<std::string> HoundCallbook::resolve(std::uint32_t hash,
                                                  unsigned width,
                                                  std::int64_t slot) const {
  std::optional<std::string> result;
  for (const auto& e : entries_) {
    if (e.slot > slot || slot - e.slot > lifetime ||
        ft8CallHash(e.call, width) != hash)
      continue;
    if (result && *result != e.call) return std::nullopt;
    result = e.call;
  }
  return result;
}
std::optional<HoundFoxMessage> parseHoundFoxMessage(
    const HoundWireMessage& wire, const HoundCallbook& calls,
    std::int64_t slot) {
  HoundFoxMessage result;
  if (!std::isfinite(wire.baseFrequencyHz) || wire.baseFrequencyHz < 200 ||
      wire.baseFrequencyHz > 900)
    return std::nullopt;
  result.audioHz = static_cast<int>(std::lround(wire.baseFrequencyHz));
  result.snrDb = std::clamp(wire.snrDb, -50, 49);
  if (wire.type == 0 && wire.subtype == 1) {
    if (!(wire.flags & thirdHashed) || !(wire.flags & hasReport) ||
        !houndStandardCall(wire.call1) || !houndStandardCall(wire.call2) ||
        wire.reportDb < -30 || wire.reportDb > 32 ||
        (wire.reportDb + 30) % 2 != 0)
      return std::nullopt;
    const auto fox = calls.resolve(wire.hash2, 10, slot);
    if (!fox) return std::nullopt;
    result.fox = *fox;
    result.acknowledgementRecipient = wire.call1;
    result.reportRecipient = wire.call2;
    result.report = wire.reportDb;
  } else if (wire.type == 1 || wire.type == 2 || wire.type == 4) {
    auto resolve = [&](const std::string& call, unsigned bit,
                       std::uint32_t hash) -> std::optional<std::string> {
      if (wire.flags & bit)
        return calls.resolve(hash, wire.type == 4 ? 12 : 22, slot);
      auto name = plain(call);
      if (!houndFoxBase(name)) return std::nullopt;
      return name;
    };
    const auto recipient = resolve(wire.call1, call1Hashed, wire.hash1);
    const auto sender = resolve(wire.call2, call2Hashed, wire.hash2);
    if (!recipient || !sender) return std::nullopt;
    result.fox = *sender;
    if (wire.exchange == "RR73")
      result.acknowledgementRecipient = *recipient;
    else if ((wire.type == 1 || wire.type == 2) && (wire.flags & hasReport) &&
             wire.reportDb >= -50 && wire.reportDb <= 49 &&
             wire.exchange == houndReport(wire.reportDb)) {
      result.reportRecipient = *recipient;
      result.report = wire.reportDb;
    } else
      return std::nullopt;
  } else
    return std::nullopt;
  return result;
}
}  // namespace shdigi
