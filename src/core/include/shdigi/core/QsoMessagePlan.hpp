// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace shdigi {

enum class QsoMessageKind { call, report, acknowledgedReport, rr73, signoff };

struct QsoMessageOption {
  QsoMessageKind kind{QsoMessageKind::call};
  std::string text;
};

// FT8/FT4 contest exchanges (WSJT-X's Field Day and RTTY Roundup modes).
enum class FtxContest { none = 0, fieldDay = 1, rttyRoundup = 2 };

struct StationIdentity {
  std::string callsign;
  std::string grid;
  FtxContest contest{FtxContest::none};
  // Field Day: class and section ("1D STX"). RTTY Roundup: state, province
  // or (for DX) a serial number ("TX", "0013").
  std::string exchange;
};

// "CQ FD", "CQ RU" or "CQ".
[[nodiscard]] std::string cqWord(FtxContest contest);
// RTTY Roundup report from SNR, as WSJT-X: 529 (weak) to 599.
[[nodiscard]] std::string roundupReport(float measuredSnrDb);
// True when the exchange is valid for the contest (checked by encoding it).
[[nodiscard]] bool validContestExchange(FtxContest contest, const std::string& exchange);

// True when a standard FT8/FT4 message can carry the call (optionally /P, /R).
[[nodiscard]] bool standardFtxCall(const std::string& call);

[[nodiscard]] std::vector<QsoMessageOption> buildQsoMessagePlan(
    const StationIdentity& station, const std::string& targetCallsign,
    float measuredSnrDb);

}  // namespace shdigi
