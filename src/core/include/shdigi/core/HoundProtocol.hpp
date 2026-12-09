// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace shdigi {
// Conventional 77-bit FT8 only. No SuperFox or Fox transmitter.
std::optional<std::uint32_t> ft8CallHash(std::string_view call, unsigned width);
bool houndStandardCall(std::string_view call);
std::optional<std::string> houndFoxBase(std::string_view call);
std::string houndReport(int db);

class HoundCallbook {
 public:
  // A Fox callbook holds only standard or slashed compound calls. A general
  // callbook (anyCall) also holds nonstandard calls such as 9A60CBM, which
  // FT8 always sends hashed.
  explicit HoundCallbook(bool anyCall = false) : anyCall_(anyCall) {}
  void learn(std::string call, std::int64_t slot);
  std::optional<std::string> resolve(std::uint32_t hash, unsigned width,
                                     std::int64_t slot) const;
  void clear() { entries_.clear(); }

 private:
  struct Entry {
    std::string call;
    std::int64_t slot;
  };
  std::vector<Entry> entries_;
  bool anyCall_{};
};

struct HoundWireMessage {
  std::string call1, call2, exchange;
  std::uint32_t type{1}, subtype{}, flags{}, hash1{}, hash2{};
  int reportDb{};
  double baseFrequencyHz{};
  int snrDb{};
};
struct HoundFoxMessage {
  std::string fox;
  std::string acknowledgementRecipient;
  std::string reportRecipient;
  std::optional<int> report;
  int audioHz{}, snrDb{};
};
std::optional<HoundFoxMessage> parseHoundFoxMessage(const HoundWireMessage&,
                                                    const HoundCallbook&,
                                                    std::int64_t slot);
}  // namespace shdigi
