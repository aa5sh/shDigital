// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/QsoMessagePlan.hpp"

#include "shdigi/core/HoundProtocol.hpp"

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

bool standardFtxCall(const std::string& call) {
  auto base = call;
  if (base.ends_with("/P") || base.ends_with("/R")) base.resize(base.size() - 2);
  return houndStandardCall(base);
}

std::vector<QsoMessageOption> buildQsoMessagePlan(
    const StationIdentity& station, const std::string& targetCallsign,
    const float measuredSnrDb) {
  if (station.callsign.empty() || station.grid.empty() ||
      targetCallsign.empty()) return {};
  const auto report = reportText(measuredSnrDb);
  const bool hisStandard = standardFtxCall(targetCallsign);
  const bool myStandard = standardFtxCall(station.callsign);
  // A compound call (HC1MD/2) does not fit a standard message: as WSJT-X,
  // send it hashed in standard messages and in full in type 4 signoffs.
  if (!hisStandard && myStandard) {
    const auto hashedHis = "<" + targetCallsign + "> " + station.callsign + " ";
    const auto fullHis = targetCallsign + " <" + station.callsign + "> ";
    return {{QsoMessageKind::call, hashedHis + station.grid},
            {QsoMessageKind::report, hashedHis + report},
            {QsoMessageKind::acknowledgedReport, hashedHis + "R" + report},
            {QsoMessageKind::rr73, fullHis + "RR73"},
            {QsoMessageKind::signoff, fullHis + "73"}};
  }
  if (hisStandard && !myStandard) {
    const auto hashedHis = "<" + targetCallsign + "> " + station.callsign;
    const auto hashedMine = targetCallsign + " <" + station.callsign + "> ";
    return {{QsoMessageKind::call, hashedHis},
            {QsoMessageKind::report, hashedMine + report},
            {QsoMessageKind::acknowledgedReport, hashedMine + "R" + report},
            {QsoMessageKind::rr73, hashedHis + " RR73"},
            {QsoMessageKind::signoff, hashedHis + " 73"}};
  }
  const auto prefix = targetCallsign + " " + station.callsign + " ";
  return {{QsoMessageKind::call, prefix + station.grid},
          {QsoMessageKind::report, prefix + report},
          {QsoMessageKind::acknowledgedReport, prefix + "R" + report},
          {QsoMessageKind::rr73, prefix + "RR73"},
          {QsoMessageKind::signoff, prefix + "73"}};
}

}  // namespace shdigi
