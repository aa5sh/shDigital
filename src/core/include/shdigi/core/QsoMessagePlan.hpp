// SPDX-License-Identifier: Apache-2.0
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

[[nodiscard]] std::vector<QsoMessageOption> buildQsoMessagePlan(
    const StationIdentity& station, const std::string& targetCallsign,
    float measuredSnrDb);

}  // namespace shdigi
