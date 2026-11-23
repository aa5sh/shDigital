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

struct StationIdentity {
  std::string callsign;
  std::string grid;
};

// True when a standard FT8/FT4 message can carry the call (optionally /P, /R).
[[nodiscard]] bool standardFtxCall(const std::string& call);

[[nodiscard]] std::vector<QsoMessageOption> buildQsoMessagePlan(
    const StationIdentity& station, const std::string& targetCallsign,
    float measuredSnrDb);

}  // namespace shdigi
