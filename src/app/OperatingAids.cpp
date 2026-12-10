// SPDX-License-Identifier: GPL-3.0-or-later
#include "OperatingAids.hpp"

#include "shdigi/core/QsoSequencer.hpp"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace aids {

bool validGrid(const QString& grid) {
  static const QRegularExpression pattern(QStringLiteral("^[A-R]{2}[0-9]{2}(?:[A-X]{2})?$"),
                                          QRegularExpression::CaseInsensitiveOption);
  // RR73 is a signoff, not a grid, in FT8/FT4 messages.
  return pattern.match(grid).hasMatch() && grid.compare(QStringLiteral("RR73"), Qt::CaseInsensitive) != 0;
}

std::optional<LatLon> gridCenter(const QString& text) {
  if (!validGrid(text)) return std::nullopt;
  const auto grid = text.toUpper();
  double lon = (grid[0].unicode() - 'A') * 20.0 - 180.0 + (grid[2].unicode() - '0') * 2.0;
  double lat = (grid[1].unicode() - 'A') * 10.0 - 90.0 + (grid[3].unicode() - '0') * 1.0;
  if (grid.size() == 6) {
    lon += (grid[4].unicode() - 'A') * (5.0 / 60.0) + 2.5 / 60.0;
    lat += (grid[5].unicode() - 'A') * (2.5 / 60.0) + 1.25 / 60.0;
  } else {
    lon += 1.0;
    lat += 0.5;
  }
  return LatLon{lat, lon};
}

std::optional<Path> path(const QString& fromGrid, const QString& toGrid) {
  const auto from = gridCenter(fromGrid);
  const auto to = gridCenter(toGrid);
  if (!from || !to) return std::nullopt;
  constexpr double radians = std::numbers::pi / 180.0;
  const double lat1 = from->lat * radians, lat2 = to->lat * radians;
  const double dLon = (to->lon - from->lon) * radians;
  const double a = std::pow(std::sin((lat2 - lat1) / 2), 2) +
                   std::cos(lat1) * std::cos(lat2) * std::pow(std::sin(dLon / 2), 2);
  const double kilometres = 2 * 6371.0 * std::asin(std::min(1.0, std::sqrt(a)));
  double bearing = std::atan2(std::sin(dLon) * std::cos(lat2),
                              std::cos(lat1) * std::sin(lat2) -
                                  std::sin(lat1) * std::cos(lat2) * std::cos(dLon)) / radians;
  if (bearing < 0) bearing += 360.0;
  return Path{kilometres, bearing};
}

namespace {
double roomAt(const int hz, const int widthHz, const std::vector<BusySignal>& busy) {
  double room = widthHz;
  for (const auto& signal : busy) {
    const double gap = std::max(signal.lowHz - (hz + widthHz), hz - (signal.lowHz + signal.widthHz));
    room = std::min(room, std::max(0.0, gap));
  }
  return room;
}
}  // namespace

std::optional<int> clearTxFrequency(const std::vector<BusySignal>& busy, const int widthHz,
                                    const int currentHz, const int lowHz, const int highHz,
                                    const std::function<bool(int)>& allowed) {
  if (widthHz <= 0 || lowHz > highHz) return std::nullopt;
  const auto ok = [&](int hz) { return hz >= lowHz && hz <= highHz && (!allowed || allowed(hz)); };
  if (ok(currentHz) && roomAt(currentHz, widthHz, busy) >= widthHz / 2.0) return currentHz;
  std::optional<int> best;
  double bestRoom = -1;
  for (int hz = lowHz; hz <= highHz; hz += 5) {
    if (!ok(hz)) continue;
    const double room = roomAt(hz, widthHz, busy);
    if (room > bestRoom || (room == bestRoom && std::abs(hz - currentHz) < std::abs(*best - currentHz))) {
      best = hz;
      bestRoom = room;
    }
  }
  return best;
}

ClockLimits clockLimits(const qint64 periodMilliseconds) {
  const double scale = periodMilliseconds > 0 ? std::min(1.0, periodMilliseconds / 15'000.0) : 1.0;
  return {std::max(0.2, 0.5 * scale), std::max(0.5, 2.0 * scale)};
}

void DtMonitor::add(qint64 slotMilliseconds, float deltaTimeSeconds, float snrDb,
                    const qint64 periodMilliseconds) {
  // Weak decodes have noisy DT estimates; they would only widen the spread.
  if (!std::isfinite(deltaTimeSeconds) || !std::isfinite(snrDb) || snrDb < -20.0F) return;
  samples_.push_back({slotMilliseconds, deltaTimeSeconds, periodMilliseconds});
  while (samples_.size() > maximumSamples) samples_.pop_front();
}

void DtMonitor::prune(qint64 nowMilliseconds) {
  while (!samples_.empty() && nowMilliseconds - samples_.front().slotMilliseconds > windowMilliseconds)
    samples_.pop_front();
}

std::optional<double> DtMonitor::median() const {
  if (samples_.size() < minimumSamples) return std::nullopt;
  std::vector<double> values;
  values.reserve(samples_.size());
  for (const auto& sample : samples_) values.push_back(sample.dt);
  const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
  std::nth_element(values.begin(), middle, values.end());
  return *middle;
}

ClockLimits DtMonitor::limits() const {
  qint64 shortest = 15'000;
  for (const auto& sample : samples_) shortest = std::min(shortest, sample.periodMilliseconds);
  return clockLimits(shortest);
}

DtMonitor::State DtMonitor::state() const {
  const auto value = median();
  if (!value) return State::unknown;
  const double offset = std::abs(*value);
  const auto limit = limits();
  return offset > limit.faultSeconds ? State::fault
       : offset > limit.warningSeconds ? State::warning : State::ok;
}

ClockHealth clockHealth(const DtMonitor& dt, const std::optional<double> ntpOffsetSeconds,
                        const ClockLimits limits) {
  if (!ntpOffsetSeconds) {
    const auto status = dt.status();
    return {dt.state(), status, QStringLiteral("decodes are ") + status.section(QStringLiteral(" · "), 0, 0)};
  }
  const auto median = dt.median();
  const auto dtText = median
      ? QStringLiteral("DT %1%2 s").arg(*median >= 0 ? "+" : "").arg(*median, 0, 'f', 2)
      : QStringLiteral("DT —");
  const double offset = *ntpOffsetSeconds;  // Positive: the PC clock is behind.
  const double error = std::abs(offset);
  const auto clockText = QStringLiteral("PC clock %1 s %2")
                             .arg(error, 0, 'f', 2).arg(offset > 0 ? "slow" : "fast");
  if (error > limits.faultSeconds)
    return {DtMonitor::State::fault, dtText + QStringLiteral(" · %1 — TX blocked, set the clock (NTP)").arg(clockText),
            clockText + QStringLiteral(" (NTP)")};
  if (error > limits.warningSeconds)
    return {DtMonitor::State::warning, dtText + QStringLiteral(" · %1 — set the clock (NTP)").arg(clockText)};
  // The clock is right, so transmit timing is too: a DT offset is receive
  // audio delay (or other stations' clocks), worth a note but never a block.
  if (const auto dtState = dt.state(); dtState == DtMonitor::State::warning || dtState == DtMonitor::State::fault)
    return {DtMonitor::State::warning, dtText + QStringLiteral(" · clock OK (NTP), likely radio audio delay")};
  return {DtMonitor::State::ok, dtText + QStringLiteral(" · clock OK")};
}

QString DtMonitor::status() const {
  const auto value = median();
  if (!value) return QStringLiteral("DT —");
  const auto text = QStringLiteral("DT %1%2 s").arg(*value >= 0 ? "+" : "").arg(*value, 0, 'f', 2);
  switch (state()) {
    case State::fault: return text + QStringLiteral(" · check PC clock — TX blocked");
    case State::warning: return text + QStringLiteral(" · check PC clock / NTP");
    default: return text;
  }
}

namespace {
// Message words without WSJT-X's "TU; " (RTTY Roundup closes one contact and
// opens the next in one message).
QStringList messageWords(const shdigi::DecodedMessage& message) {
  auto text = QString::fromStdString(message.text).toUpper();
  text.remove('<').remove('>');
  auto words = text.simplified().split(' ');
  if (!words.isEmpty() && words.front() == QStringLiteral("TU;")) words.removeFirst();
  return words;
}

bool contestWords(const QString& first, const QString& second) {
  return shdigi::QsoSequencer::contestExchange(first.toStdString(), second.toStdString());
}
}  // namespace

std::optional<QString> CallerQueue::callerOf(const shdigi::DecodedMessage& message,
                                             const QString& myCall) {
  const auto words = messageWords(message);
  // A contest exchange ("MYCALL W9XYZ 6A WI") opens a contact like a grid.
  if (words.size() == 4 && !myCall.isEmpty() && words[0] == myCall && words[1] != myCall &&
      !words[1].contains(QStringLiteral("...")) && contestWords(words[2], words[3]))
    return words[1];
  // "<MYCALL> HC1MD/2": a compound call answering with a type 4 message.
  if (words.size() == 2 && !myCall.isEmpty() && words[0] == myCall && words[1] != myCall &&
      words[1].contains('/') && !words[1].contains(QStringLiteral("...")))
    return words[1];
  if (words.size() != 3 || myCall.isEmpty() || words[0] != myCall || words[1] == myCall) return std::nullopt;
  const auto& payload = words[2];
  static const QRegularExpression report(QStringLiteral("^[+-][0-9]{2}$"));
  // A grid or plain report opens a contact; R-reports and signoffs continue one.
  if (!(payload.size() == 4 && validGrid(payload)) && !report.match(payload).hasMatch()) return std::nullopt;
  if (words[1].contains(QStringLiteral("..."))) return std::nullopt;
  return words[1];
}

std::optional<QString> CallerQueue::rogerReportOf(const shdigi::DecodedMessage& message,
                                                  const QString& myCall) {
  const auto words = messageWords(message);
  // "MYCALL W9XYZ R 6A WI": the contest form of an R-report.
  if (words.size() == 5 && !myCall.isEmpty() && words[0] == myCall && words[1] != myCall &&
      !words[1].contains(QStringLiteral("...")) && words[2] == QStringLiteral("R") &&
      contestWords(words[3], words[4]))
    return words[1];
  static const QRegularExpression roger(QStringLiteral("^R[+-][0-9]{2}$"));
  if (words.size() != 3 || myCall.isEmpty() || words[0] != myCall || words[1] == myCall ||
      words[1].contains(QStringLiteral("...")) || !roger.match(words[2]).hasMatch())
    return std::nullopt;
  return words[1];
}

void CallerQueue::noteSignoff(const QString& call, qint64 slotMilliseconds) {
  std::erase_if(signoffs_, [&call](const auto& entry) { return entry.first == call; });
  signoffs_.emplace_back(call, slotMilliseconds);
  if (signoffs_.size() > 16) signoffs_.erase(signoffs_.begin());
}

bool CallerQueue::recentlySignedOff(const QString& call, qint64 nowMilliseconds,
                                    qint64 maximumAgeMilliseconds) const {
  return std::ranges::any_of(signoffs_, [&](const auto& entry) {
    return entry.first == call && nowMilliseconds - entry.second <= maximumAgeMilliseconds;
  });
}

void CallerQueue::noteAbandoned(const QString& call, qint64 slotMilliseconds) {
  std::erase_if(abandoned_, [&call](const auto& entry) { return entry.first == call; });
  abandoned_.emplace_back(call, slotMilliseconds);
  if (abandoned_.size() > 16) abandoned_.erase(abandoned_.begin());
}

bool CallerQueue::recentlyAbandoned(const QString& call, qint64 nowMilliseconds,
                                    qint64 maximumAgeMilliseconds) const {
  return std::ranges::any_of(abandoned_, [&](const auto& entry) {
    return entry.first == call && nowMilliseconds - entry.second <= maximumAgeMilliseconds;
  });
}

void CallerQueue::observe(const Caller& caller) {
  const auto existing = std::find_if(callers_.begin(), callers_.end(),
      [&caller](const Caller& other) { return other.call == caller.call; });
  if (existing != callers_.end()) {
    // Keep the original arrival order; refresh the latest signal.
    const auto order = existing->order;
    *existing = caller;
    existing->order = order;
    return;
  }
  auto added = caller;
  added.order = nextOrder_++;
  callers_.push_back(added);
}

void CallerQueue::remove(const QString& call) {
  std::erase_if(callers_, [&call](const Caller& caller) { return caller.call == call; });
}

void CallerQueue::prune(qint64 nowMilliseconds, qint64 maximumAgeMilliseconds) {
  std::erase_if(callers_, [&](const Caller& caller) {
    return nowMilliseconds - caller.slotMilliseconds > maximumAgeMilliseconds;
  });
}

std::vector<Caller> CallerQueue::ordered(CallerPolicy policy) const {
  auto result = callers_;
  std::stable_sort(result.begin(), result.end(), [policy](const Caller& a, const Caller& b) {
    // Finishing a contact takes one RR73; it goes before any new caller.
    if (a.repeatSignoff != b.repeatSignoff) return a.repeatSignoff;
    // A contact already under way resumes before a new one starts.
    if (a.lateReply != b.lateReply) return a.lateReply;
    if (policy == CallerPolicy::newDxccFirst && a.newDxcc != b.newDxcc) return a.newDxcc;
    if (policy == CallerPolicy::firstIn) return a.order < b.order;
    if (a.snrDb != b.snrDb) return a.snrDb > b.snrDb;
    return a.order < b.order;
  });
  return result;
}

std::optional<Caller> CallerQueue::best(CallerPolicy policy, qint64 notBeforeMilliseconds) const {
  for (const auto& caller : ordered(policy))
    if (caller.slotMilliseconds >= notBeforeMilliseconds && (caller.repeatSignoff || !caller.workedToday)) return caller;
  return std::nullopt;
}

}  // namespace aids
