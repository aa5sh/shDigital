// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace shdigi {

enum class QsoSequenceState {
  idle, callingCq, awaitingTransmit, waitingForReport, waitingForRReport,
  waitingForRoger, waitingFor73, complete
};

class QsoSequencer {
 public:
  static constexpr int cqMessageIndex = 5;
  [[nodiscard]] bool start(std::string myCall, std::string dxCall,
                           int messageIndex);
  [[nodiscard]] bool startCq(std::string myCall);
  // Contest exchanges ("6A WI", "R 579 TX") stand for reports, and the QSO
  // ends when the partner's RR73 arrives (no 73 is sent). Kept across reset().
  void setContest(bool contest) noexcept { contest_ = contest; }
  [[nodiscard]] bool contest() const noexcept { return contest_; }
  // "6A WI" (Field Day) or "579 WI" / "559 0013" (RTTY Roundup), as words.
  [[nodiscard]] static bool contestExchange(const std::string& first, const std::string& second);
  [[nodiscard]] const std::string& targetCall() const noexcept { return dxCall_; }
  // No value: another sender/unrecognized text. Empty: target is available;
  // otherwise: target is addressing the returned station.
  [[nodiscard]] static std::optional<std::string> targetActivity(
      const std::string& text, const std::string& myCall, const std::string& target);
  // True when the text is target sending to myCall. A multi-stream station
  // (MSHV multi-answer, a DXpedition) sends this alongside messages to
  // other callers in the same period, so it outranks their busy activity.
  [[nodiscard]] static bool addressesMe(
      const std::string& text, const std::string& myCall, const std::string& target);
  // A DXpedition (type 0.1) message "A RR73; B FOX +NN" is two messages in
  // one: "A FOX RR73" and "B FOX +NN". Returns the half addressed to myCall,
  // else the report half; any other text is returned unchanged.
  [[nodiscard]] static std::string directedPart(const std::string& text, const std::string& myCall);
  void selectMessage(int messageIndex);
  [[nodiscard]] bool noteTransmitCompleted(int messageIndex,
                                           std::int64_t slotStartNanoseconds = 0);
  void enableAutomatic(int maximumAttempts);
  void stopAutomatic();
  [[nodiscard]] bool automatic() const noexcept { return automatic_; }
  [[nodiscard]] bool listening() const noexcept { return listening_; }
  [[nodiscard]] std::int64_t lastTransmitSlot() const noexcept { return lastTransmitSlot_; }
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

  bool contest_{};
  bool automatic_{};
  bool listening_{};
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
