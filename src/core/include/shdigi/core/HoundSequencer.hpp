// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <optional>

#include "shdigi/core/HoundProtocol.hpp"

namespace shdigi {
enum class HoundPhase { idle, calling, exchanging, complete, stopped };
struct HoundTransmission {
  std::string message;
  int audioHz{};
  int parity{1};
  bool acknowledgedReport{};
};
class HoundSequencer {
 public:
  static constexpr std::int64_t period = 15'000'000'000LL;
  bool start(std::string myCall, std::string grid, std::string fox,
             int callingHz, int maximumAttempts, std::int64_t now);
  void stop(std::string reason);
  void checkHealth(std::int64_t now, bool clockHealthy, bool routeReady);
  // One receive window at a time, including empty windows for retries.
  bool observe(std::int64_t slot, std::int64_t now,
               const std::vector<HoundFoxMessage>& messages);
  std::optional<HoundTransmission> nextTransmission() const;
  bool transmitted(std::int64_t slot, bool acknowledgedReport);
  HoundPhase phase() const { return phase_; }
  bool active() const {
    return phase_ == HoundPhase::calling || phase_ == HoundPhase::exchanging;
  }
  std::string status() const;
  const std::string& reason() const { return reason_; }
  const std::string& fox() const { return fox_; }
  std::optional<int> reportReceived() const { return reportReceived_; }
  std::optional<int> reportSent() const { return reportSent_; }

 private:
  HoundPhase phase_{HoundPhase::idle};
  std::string myCall_, grid_, fox_, foxBase_, reason_;
  int callingHz_{}, foxHz_{}, lastAudioHz_{}, maximumAttempts_{3}, attempts_{};
  std::int64_t authorizedAt_{}, lastReceive_{-1}, lastTransmit_{-1};
  bool pending_{}, reportTransmitted_{};
  std::optional<int> reportReceived_, reportSent_;
};
}  // namespace shdigi
