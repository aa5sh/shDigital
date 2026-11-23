// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/decoder/NativeDecoder.hpp"

#include <QString>
#include <QVariantList>

#include <deque>
#include <optional>
#include <vector>

namespace aids {

// Maidenhead grid (4 or 6 characters) to the centre of the square.
struct LatLon { double lat{}, lon{}; };
[[nodiscard]] std::optional<LatLon> gridCenter(const QString& grid);
[[nodiscard]] bool validGrid(const QString& grid);

struct Path { double kilometres{}; double bearingDegrees{}; };
[[nodiscard]] std::optional<Path> path(const QString& fromGrid, const QString& toGrid);

// Rolling median of decode DT. DT includes the receive audio latency as well
// as the clock error, so only large offsets are treated as faults.
class DtMonitor {
 public:
  enum class State { unknown, ok, warning, fault };
  static constexpr double warningSeconds = 0.5;
  static constexpr double faultSeconds = 2.0;
  void add(qint64 slotMilliseconds, float deltaTimeSeconds, float snrDb);
  void prune(qint64 nowMilliseconds);
  void clear() { samples_.clear(); }
  [[nodiscard]] std::optional<double> median() const;
  [[nodiscard]] State state() const;
  [[nodiscard]] QString status() const;

 private:
  struct Sample { qint64 slotMilliseconds; double dt; };
  static constexpr qint64 windowMilliseconds = 3 * 60 * 1000;
  static constexpr std::size_t minimumSamples = 8;
  static constexpr std::size_t maximumSamples = 300;
  std::deque<Sample> samples_;
};

// Stations calling us: "MYCALL THEIRCALL <grid|report>".
struct Caller {
  QString call;
  QString grid;
  qint64 slotMilliseconds{};
  float snrDb{};
  bool newDxcc{};
  bool workedToday{};
  quint64 order{};
  shdigi::DecodedMessage message;
};

enum class CallerPolicy { firstIn = 0, strongest = 1, newDxccFirst = 2 };

class CallerQueue {
 public:
  // Returns the caller's call when the message is a fresh call to us.
  static std::optional<QString> callerOf(const shdigi::DecodedMessage& message,
                                         const QString& myCall);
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
  quint64 nextOrder_{};
};

}  // namespace aids
