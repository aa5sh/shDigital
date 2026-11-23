// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/QsoMessagePlan.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace shdigi {
namespace {
std::string reportText(const float measuredSnrDb) {
  const int report = std::clamp(static_cast<int>(std::lround(measuredSnrDb)),
                                -24, 24);
  std::ostringstream output;
  output << (report >= 0 ? '+' : '-') << std::setw(2) << std::setfill('0')
         << std::abs(report);
  return output.str();
}
}  // namespace

std::vector<QsoMessageOption> buildQsoMessagePlan(
    const StationIdentity& station, const std::string& targetCallsign,
    const float measuredSnrDb) {
  if (station.callsign.empty() || station.grid.empty() ||
      targetCallsign.empty()) return {};
  const auto prefix = targetCallsign + " " + station.callsign + " ";
  const auto report = reportText(measuredSnrDb);
  return {{QsoMessageKind::call, prefix + station.grid},
          {QsoMessageKind::report, prefix + report},
          {QsoMessageKind::acknowledgedReport, prefix + "R" + report},
          {QsoMessageKind::rr73, prefix + "RR73"},
          {QsoMessageKind::signoff, prefix + "73"}};
}

}  // namespace shdigi
