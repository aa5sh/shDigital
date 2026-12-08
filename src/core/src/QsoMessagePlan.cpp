// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/QsoMessagePlan.hpp"

#include "shdigi/core/HoundProtocol.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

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

std::string cqWord(const FtxContest contest) {
  switch (contest) {
    case FtxContest::fieldDay: return "CQ FD";
    case FtxContest::rttyRoundup: return "CQ RU";
    case FtxContest::none: break;
  }
  return "CQ";
}

std::string roundupReport(const float measuredSnrDb) {
  const int s = std::clamp(static_cast<int>(std::lround(measuredSnrDb + 36)) / 6, 2, 9);
  return "5" + std::to_string(s) + "9";
}

bool validContestExchange(const FtxContest contest, const std::string& exchange) {
  std::istringstream input(exchange);
  std::vector<std::string> words;
  for (std::string word; input >> word;) words.push_back(word);
  if (contest == FtxContest::fieldDay) {
    if (words.size() != 2 || words[0].size() < 2 || words[0].size() > 3) return false;
    const char cls = words[0].back();
    if (cls < 'A' || cls > 'F') return false;
    for (std::size_t i = 0; i + 1 < words[0].size(); ++i)
      if (!std::isdigit(static_cast<unsigned char>(words[0][i]))) return false;
    const int transmitters = std::stoi(words[0].substr(0, words[0].size() - 1));
    if (transmitters < 1 || transmitters > 32) return false;
    static const std::vector<std::string> sections{
        "AB", "AK", "AL", "AR", "AZ", "BC", "CO", "CT", "DE", "EB", "EMA", "ENY", "EPA", "EWA", "GA",
        "GTA", "IA", "ID", "IL", "IN", "KS", "KY", "LA", "LAX", "MAR", "MB", "MDC", "ME", "MI", "MN",
        "MO", "MS", "MT", "NC", "ND", "NE", "NFL", "NH", "NL", "NLI", "NM", "NNJ", "NNY", "NT", "NTX",
        "NV", "OH", "OK", "ONE", "ONN", "ONS", "OR", "ORG", "PAC", "PR", "QC", "RI", "SB", "SC", "SCV",
        "SD", "SDG", "SF", "SFL", "SJV", "SK", "SNJ", "STX", "SV", "TN", "UT", "VA", "VI", "VT", "WCF",
        "WI", "WMA", "WNY", "WPA", "WTX", "WV", "WWA", "WY", "DX"};
    return std::ranges::find(sections, words[1]) != sections.end();
  }
  if (contest == FtxContest::rttyRoundup) {
    if (words.size() != 1) return false;
    const auto& value = words[0];
    if (!value.empty() && value.size() <= 4 &&
        std::ranges::all_of(value, [](unsigned char c) { return std::isdigit(c); }))
      return std::stoi(value) >= 1;
    static const std::vector<std::string> states{
        "AL", "AK", "AZ", "AR", "CA", "CO", "CT", "DE", "FL", "GA", "HI", "ID", "IL", "IN", "IA", "KS",
        "KY", "LA", "ME", "MD", "MA", "MI", "MN", "MS", "MO", "MT", "NE", "NV", "NH", "NJ", "NM", "NY",
        "NC", "ND", "OH", "OK", "OR", "PA", "RI", "SC", "SD", "TN", "TX", "UT", "VT", "VA", "WA", "WV",
        "WI", "WY", "NB", "NS", "QC", "ON", "MB", "SK", "AB", "BC", "NWT", "NF", "LB", "NU", "YT", "PEI", "DC"};
    return std::ranges::find(states, value) != states.end();
  }
  return false;
}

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
  // Contest exchanges replace grid and report: call (or answer) with the
  // exchange, acknowledge with R plus the exchange, then RR73.
  if (station.contest != FtxContest::none && hisStandard && myStandard &&
      targetCallsign.find('/') == std::string::npos && station.callsign.find('/') == std::string::npos &&
      validContestExchange(station.contest, station.exchange)) {
    const auto exchange = station.contest == FtxContest::rttyRoundup
        ? roundupReport(measuredSnrDb) + " " + station.exchange : station.exchange;
    return {{QsoMessageKind::call, prefix + exchange},
            {QsoMessageKind::report, prefix + exchange},
            {QsoMessageKind::acknowledgedReport, prefix + "R " + exchange},
            {QsoMessageKind::rr73, prefix + "RR73"},
            {QsoMessageKind::signoff, prefix + "73"}};
  }
  return {{QsoMessageKind::call, prefix + station.grid},
          {QsoMessageKind::report, prefix + report},
          {QsoMessageKind::acknowledgedReport, prefix + "R" + report},
          {QsoMessageKind::rr73, prefix + "RR73"},
          {QsoMessageKind::signoff, prefix + "73"}};
}

}  // namespace shdigi
