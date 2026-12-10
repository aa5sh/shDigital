// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/decoder/NativeDecoder.hpp"

#include <QString>
#include <QVariantList>

#include <deque>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace aids {

// A signal heard recently: lowest tone and width above it.
struct BusySignal {
  double lowHz{};
  double widthHz{};
};

// The TX audio frequency (lowest tone) with the most room for a signal
// widthHz wide, searched from lowHz to highHz in 5 Hz steps. Room counts up
// to one signal width; among equally clear spots the one closest to currentHz
// wins, so TX moves as little as needed. currentHz is kept when it already
// has half a signal width of room. Empty when no spot in range is allowed.
[[nodiscard]] std::optional<int> clearTxFrequency(const std::vector<BusySignal>& busy, int widthHz,
                                                  int currentHz, int lowHz, int highHz,
                                                  const std::function<bool(int)>& allowed = {});

// Maidenhead grid (4 or 6 characters) to the centre of the square.
struct LatLon { double lat{}, lon{}; };
[[nodiscard]] std::optional<LatLon> gridCenter(const QString& grid);
[[nodiscard]] bool validGrid(const QString& grid);

struct Path { double kilometres{}; double bearingDegrees{}; };
[[nodiscard]] std::optional<Path> path(const QString& fromGrid, const QString& toGrid);

// How far off the clock may be for a T/R period: FT8's 0.5 s warning and
// 2 s TX block, scaled down with shorter periods (FT4 half, FT2 a quarter),
// but never below 0.2 s and 0.5 s.
struct ClockLimits {
  double warningSeconds{0.5};
  double faultSeconds{2.0};
};
[[nodiscard]] ClockLimits clockLimits(qint64 periodMilliseconds);

// Rolling median of decode DT. DT includes the receive audio latency as well
// as the clock error, so only large offsets are treated as faults.
class DtMonitor {
 public:
  enum class State { unknown, ok, warning, fault };
  void add(qint64 slotMilliseconds, float deltaTimeSeconds, float snrDb,
           qint64 periodMilliseconds = 15'000);
  void prune(qint64 nowMilliseconds);
  void clear() { samples_.clear(); }
  [[nodiscard]] std::optional<double> median() const;
  // Limits of the shortest period decoded recently (FT8's when unknown).
  [[nodiscard]] ClockLimits limits() const;
  [[nodiscard]] State state() const;
  [[nodiscard]] QString status() const;

 private:
  struct Sample { qint64 slotMilliseconds; double dt; qint64 periodMilliseconds; };
  static constexpr qint64 windowMilliseconds = 3 * 60 * 1000;
  static constexpr std::size_t minimumSamples = 8;
  static constexpr std::size_t maximumSamples = 300;
  std::deque<Sample> samples_;
};

// The clock as shown and enforced: the NTP offset (server minus PC clock),
// when known, decides; decode DT then only explains itself. Without NTP the
// DT median alone is used, as before.
struct ClockHealth {
  DtMonitor::State state{DtMonitor::State::unknown};
  QString text;
  QString reason;  // For a fault: what blocks TX, e.g. "PC clock 2.40 s slow (NTP)".
};
[[nodiscard]] ClockHealth clockHealth(const DtMonitor& dt, std::optional<double> ntpOffsetSeconds,
                                      ClockLimits limits);

// Stations calling us: "MYCALL THEIRCALL <grid|report>".
struct Caller {
  QString call;
  QString grid;
  qint64 slotMilliseconds{};
  float snrDb{};
  bool newDxcc{};
  bool workedToday{};
  // Repeating an R-report after our RR73: they missed it, so it is resent
  // ahead of new callers even though the contact is already logged.
  bool repeatSignoff{};
  // Answering (often with an R-report) just after we gave up calling them:
  // the contact picks up where it stopped, ahead of new callers.
  bool lateReply{};
  quint64 order{};
  shdigi::DecodedMessage message;
};

enum class CallerPolicy { firstIn = 0, strongest = 1, newDxccFirst = 2 };

class CallerQueue {
 public:
  // Returns the caller's call when the message is a fresh call to us.
  static std::optional<QString> callerOf(const shdigi::DecodedMessage& message,
                                         const QString& myCall);
  // Returns the sender of "<MYCALL> CALL R+NN" (a roger report to us).
  static std::optional<QString> rogerReportOf(const shdigi::DecodedMessage& message,
                                              const QString& myCall);
  // Our RR73 to this station; a repeated R-report from it soon after means
  // the RR73 was not copied.
  void noteSignoff(const QString& call, qint64 slotMilliseconds);
  [[nodiscard]] bool recentlySignedOff(const QString& call, qint64 nowMilliseconds,
                                       qint64 maximumAgeMilliseconds) const;
  // A station we stopped calling for lack of a reply; a reply from it soon
  // after resumes the contact.
  void noteAbandoned(const QString& call, qint64 slotMilliseconds);
  [[nodiscard]] bool recentlyAbandoned(const QString& call, qint64 nowMilliseconds,
                                       qint64 maximumAgeMilliseconds) const;
  void observe(const Caller& caller);
  void remove(const QString& call);
  void prune(qint64 nowMilliseconds, qint64 maximumAgeMilliseconds);
  void clear() { callers_.clear(); }
  [[nodiscard]] const std::vector<Caller>& callers() const { return callers_; }
  // Callers ordered best first for the policy.
  [[nodiscard]] std::vector<Caller> ordered(CallerPolicy policy) const;
  [[nodiscard]] std::optional<Caller> best(CallerPolicy policy, qint64 notBeforeMilliseconds) const;

 private:
  std::vector<Caller> callers_;
  std::vector<std::pair<QString, qint64>> signoffs_;
  std::vector<std::pair<QString, qint64>> abandoned_;
  quint64 nextOrder_{};
};

}  // namespace aids
