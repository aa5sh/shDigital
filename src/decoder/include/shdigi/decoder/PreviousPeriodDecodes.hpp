// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/decoder/NativeDecoder.hpp"

#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <vector>

namespace shdigi {

// The stations a receiver decoded in one FT8 period, as WSJT-X's ft8_a7_save
// keeps them, turned into the messages each may send next (ft8_a7d): bare
// calls, RRR, RR73, 73, its CQ, its grid, and every report from -50 to +49
// with and without R. A CQ caller gets "QU1RK" decoys in place of the
// directed forms, so only its CQ can be reported.
[[nodiscard]] std::vector<PreviousPeriodStation> previousPeriodStations(
    const std::vector<DecodedMessage>& decodes);

// Per-receiver FT8 decodes, kept so a window can be given the stations heard
// one same-parity period (30 s) earlier. Thread-safe.
class PreviousPeriodDecodes {
 public:
  void record(const DecodeBatch& batch);
  [[nodiscard]] std::vector<PreviousPeriodStation> stationsBefore(
      const ReceiverId& receiver, DigitalMode mode,
      std::int64_t slotStartEpochNanoseconds) const;

 private:
  struct Period {
    std::int64_t slotStartEpochNanoseconds{0};
    DigitalMode mode{DigitalMode::ft8};
    std::vector<DecodedMessage> decodes;
  };
  mutable std::mutex mutex_;
  std::map<ReceiverId, std::deque<Period>> periods_;
};

}  // namespace shdigi
