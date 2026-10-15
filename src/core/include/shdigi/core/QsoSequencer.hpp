// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace shdigi {

enum class QsoSequenceState {
  idle, awaitingTransmit, waitingForReport, waitingForRReport,
  waitingForRoger, waitingFor73, complete
};

class QsoSequencer {
 public:
  [[nodiscard]] bool start(std::string myCall, std::string dxCall,
                           int messageIndex);
  void selectMessage(int messageIndex);
  [[nodiscard]] bool noteTransmitCompleted(int messageIndex,
                                           std::int64_t slotStartNanoseconds = 0);
  void enableAutomatic(int maximumAttempts);
  void stopAutomatic();
  [[nodiscard]] bool automatic() const noexcept { return automatic_; }
  [[nodiscard]] bool pausedForOtherQso() const noexcept {
    return !busyCall_.empty();
  }
  [[nodiscard]] bool beginReceivePeriod(std::int64_t slotStartNanoseconds,
                                        std::int64_t slotDurationNanoseconds);
  [[nodiscard]] std::optional<int> nextAutomaticMessage();
  [[nodiscard]] std::optional<int> observeDecode(const std::string& text);
  void reset();

  [[nodiscard]] QsoSequenceState state() const noexcept { return state_; }
  [[nodiscard]] std::string status() const;

 private:
  [[nodiscard]] bool directedToUs(const std::string& first,
                                  const std::string& second) const;

  bool automatic_{};
  bool attemptsExhausted_{};
  int maximumAttempts_{3};
  int completedAttempts_{};
  std::int64_t lastTransmitSlot_{};
  std::int64_t lastReceiveSlot_{-1};
  std::string myCall_;
  std::string dxCall_;
  std::string busyCall_;
  int selectedMessage_{-1};
  QsoSequenceState state_{QsoSequenceState::idle};
};

}  // namespace shdigi
