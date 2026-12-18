// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/QsoSequencer.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

namespace shdigi {
namespace {
std::string normalized(std::string call) {
  call.erase(std::remove(call.begin(), call.end(), '<'), call.end());
  call.erase(std::remove(call.begin(), call.end(), '>'), call.end());
  std::ranges::transform(call, call.begin(),
                         [](const unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return call;
}

bool sameCall(const std::string& first, const std::string& second) {
  const auto left = normalized(first);
  const auto right = normalized(second);
  if (left == right) return true;
  const auto matchesComponent = [](const std::string& full,
                                   const std::string& plain) {
    if (plain.find('/') != std::string::npos) return false;
    std::size_t begin = 0;
    while (begin < full.size()) {
      const auto end = full.find('/', begin);
      if (full.substr(begin, end - begin) == plain) return true;
      if (end == std::string::npos) break;
      begin = end + 1;
    }
    return false;
  };
  return matchesComponent(left, right) || matchesComponent(right, left);
}

// Contest exchanges: Field Day "6A WI" (1-32 transmitters, class A-F, a
// section) and RTTY Roundup "579 WI" (a 5x9 report, then a state, province
// or serial number).
bool exchangeWords(const std::string& first, const std::string& second) {
  const auto alpha = [](const std::string& value) {
    return value.size() >= 2 && value.size() <= 3 &&
        std::ranges::all_of(value, [](unsigned char c) { return std::isupper(c) != 0; });
  };
  const bool fieldDay = first.size() >= 2 && first.size() <= 3 && first.back() >= 'A' && first.back() <= 'F' &&
      std::all_of(first.begin(), first.end() - 1, [](unsigned char c) { return std::isdigit(c) != 0; }) &&
      alpha(second);
  const bool roundup = first.size() == 3 && first[0] == '5' && first[1] >= '2' && first[1] <= '9' &&
      first[2] == '9' &&
      (alpha(second) || (!second.empty() && second.size() <= 4 &&
                         std::ranges::all_of(second, [](unsigned char c) { return std::isdigit(c) != 0; })));
  return fieldDay || roundup;
}

std::vector<std::string> fields(const std::string& text) {
  std::istringstream input(text);
  std::vector<std::string> result;
  for (std::string field; input >> field;) result.push_back(normalized(field));
  // "TU; K1ABC W9XYZ 579 WI": the TU closes the previous contact.
  if (!result.empty() && result[0] == "TU;") result.erase(result.begin());
  // A contest exchange takes the place of a report, R-exchange of an R-report.
  if (result.size() == 5 && result[2] == "R" && exchangeWords(result[3], result[4]))
    result = {result[0], result[1], "R+00"};
  else if (result.size() == 4 && result[0] != "CQ" && exchangeWords(result[2], result[3]))
    result = {result[0], result[1], "+00"};
  return result;
}

bool signalReport(const std::string& value) {
  if (value.size() != 3 || (value[0] != '+' && value[0] != '-')) return false;
  return std::isdigit(static_cast<unsigned char>(value[1])) &&
         std::isdigit(static_cast<unsigned char>(value[2]));
}

bool acknowledgedReport(const std::string& value) {
  return value.size() == 4 && value[0] == 'R' &&
         signalReport(value.substr(1));
}

bool qsoClosingMessage(const std::string& value) {
  return value == "RR73" || value == "73";
}
}  // namespace

std::string QsoSequencer::directedPart(const std::string& text, const std::string& myCall) {
  std::istringstream input(text);
  std::vector<std::string> words;
  for (std::string word; input >> word;) words.push_back(word);
  if (words.size() != 5 || normalized(words[1]) != "RR73;") return text;
  if (sameCall(words[0], normalized(myCall))) return words[0] + ' ' + words[3] + " RR73";
  return words[2] + ' ' + words[3] + ' ' + words[4];
}

bool QsoSequencer::contestExchange(const std::string& first, const std::string& second) {
  return exchangeWords(first, second);
}

std::optional<std::string> QsoSequencer::targetActivity(
    const std::string& text, const std::string& myCall, const std::string& target) {
  const auto part = directedPart(text, myCall);
  const auto words = fields(part);
  // A fox works many stations at once: its replies to others never block us.
  if (part != text && words.size() >= 3 && sameCall(words[1], target) && !sameCall(words[0], myCall))
    return std::string{};
  const auto dx = normalized(target);
  if (dx.empty() || words.size() < 3) return std::nullopt;
  if (words[0] == "CQ") {
    // CQ CALL GRID, qualified CQ DX/CQ POTA CALL GRID and free-text
    // CQ WV W1AW/8 (a grid never matches a call).
    if (sameCall(words[1], dx) || sameCall(words[2], dx)) return std::string{};
    return std::nullopt;
  }
  if (!sameCall(words[1], dx)) return std::nullopt;
  if (sameCall(words[0], myCall) || qsoClosingMessage(words[2])) return std::string{};
  return words[0];
}

bool QsoSequencer::addressesMe(
    const std::string& text, const std::string& myCall, const std::string& target) {
  const auto words = fields(directedPart(text, myCall));
  return words.size() >= 3 && !normalized(myCall).empty() && !normalized(target).empty() &&
      sameCall(words[0], myCall) && sameCall(words[1], target);
}

bool QsoSequencer::start(std::string myCall, std::string dxCall,
                         const int messageIndex) {
  reset();
  myCall_ = normalized(std::move(myCall));
  dxCall_ = normalized(std::move(dxCall));
  if (myCall_.empty() || dxCall_.empty() || messageIndex < 0 ||
      messageIndex > 4) {
    reset();
    return false;
  }
  selectedMessage_ = messageIndex;
  state_ = QsoSequenceState::awaitingTransmit;
  return true;
}

bool QsoSequencer::startCq(std::string myCall) {
  reset();
  myCall_ = normalized(std::move(myCall));
  if (myCall_.empty()) return false;
  selectedMessage_ = cqMessageIndex;
  state_ = QsoSequenceState::awaitingTransmit;
  return true;
}

void QsoSequencer::selectMessage(const int messageIndex) {
  if (state_ == QsoSequenceState::idle || messageIndex < 0 || messageIndex > cqMessageIndex)
    return;
  selectedMessage_ = messageIndex;
  state_ = QsoSequenceState::awaitingTransmit;
}

void QsoSequencer::enableAutomatic(const int maximumAttempts) {
  if (state_ != QsoSequenceState::awaitingTransmit) return;
  maximumAttempts_ = std::clamp(maximumAttempts, 1, 10);
  completedAttempts_ = 0;
  attemptsExhausted_ = false;
  automatic_ = true;
  listening_ = true;
}

void QsoSequencer::stopAutomatic() { automatic_ = false; listening_ = false; }

bool QsoSequencer::beginReceivePeriod(const std::int64_t slotStart,
                                      const std::int64_t slotDuration) {
  if (!listening_ || slotDuration <= 0 || slotStart <= lastTransmitSlot_ ||
      slotStart <= lastReceiveSlot_ ||
      state_ == QsoSequenceState::awaitingTransmit ||
      state_ == QsoSequenceState::complete || state_ == QsoSequenceState::idle ||
      (slotStart / slotDuration) % 2 == (lastTransmitSlot_ / slotDuration) % 2)
    return false;
  lastReceiveSlot_ = slotStart;
  return true;
}

std::optional<int> QsoSequencer::nextAutomaticMessage() {
  if (!automatic_ || state_ == QsoSequenceState::idle ||
      state_ == QsoSequenceState::complete || !busyCall_.empty())
    return std::nullopt;
  if (completedAttempts_ >= maximumAttempts_) {
    attemptsExhausted_ = true;
    automatic_ = false;
    return std::nullopt;
  }
  state_ = QsoSequenceState::awaitingTransmit;
  return selectedMessage_;
}

bool QsoSequencer::noteTransmitCompleted(const int messageIndex,
                                        const std::int64_t slotStart) {
  if (state_ != QsoSequenceState::awaitingTransmit ||
      messageIndex != selectedMessage_) return false;
  lastTransmitSlot_ = slotStart;
  ++completedAttempts_;
  switch (messageIndex) {
    case cqMessageIndex: state_ = QsoSequenceState::callingCq; break;
    case 0: state_ = QsoSequenceState::waitingForReport; break;
    case 1: state_ = QsoSequenceState::waitingForRReport; break;
    case 2: state_ = QsoSequenceState::waitingForRoger; break;
    case 3: // RR73 is sent once; no returning 73 is required.
    case 4: state_ = QsoSequenceState::complete; automatic_ = false; listening_ = false; break;
    default: return false;
  }
  return true;
}

std::optional<int> QsoSequencer::observeDecode(const std::string& message) {
  const auto text = directedPart(message, myCall_);
  const auto words = fields(text);
  // A compound-call station answers a CQ with "<MYCALL> HC1MD/2" (type 4).
  if (state_ == QsoSequenceState::callingCq && listening_ && words.size() == 2 &&
      words[0] == myCall_ && words[1] != myCall_ && words[1].size() >= 3 &&
      text.find('/') != std::string::npos) {
    dxCall_ = words[1];
    selectedMessage_ = 1;
    completedAttempts_ = 0;
    attemptsExhausted_ = false;
    automatic_ = true;
    state_ = QsoSequenceState::awaitingTransmit;
    return selectedMessage_;
  }
  if (words.size() < 3) return std::nullopt;

  if (state_ == QsoSequenceState::callingCq && listening_ &&
      words.size() == 3 && words[0] == myCall_ && words[1] != myCall_ &&
      words[1].size() >= 3 && words[1].size() <= 11 &&
      words[1].find_first_of("0123456789") != std::string::npos &&
      std::ranges::any_of(words[1], [](unsigned char c) { return std::isalpha(c); }) &&
      std::ranges::all_of(words[1], [](unsigned char c) { return std::isalnum(c); })) {
    const auto& payload = words[2];
    const bool grid = payload.size() == 4 && payload[0] >= 'A' && payload[0] <= 'R' &&
        payload[1] >= 'A' && payload[1] <= 'R' &&
        std::isdigit(static_cast<unsigned char>(payload[2])) &&
        std::isdigit(static_cast<unsigned char>(payload[3]));
    if (qsoClosingMessage(payload) || (!grid && !signalReport(payload))) return std::nullopt;
    dxCall_ = words[1];
    selectedMessage_ = signalReport(payload) ? 2 : 1;
    completedAttempts_ = 0;
    attemptsExhausted_ = false;
    automatic_ = true;
    state_ = QsoSequenceState::awaitingTransmit;
    return selectedMessage_;
  }

  // Standard FTx directed messages are "destination sender payload".  If
  // our target answers somebody else while we are retrying, yield the
  // frequency until that exchange closes rather than calling over it.
  if (const auto activity = targetActivity(text, myCall_, dxCall_)) {
    if (activity->empty() && qsoClosingMessage(words[2]) && words[0] != myCall_ &&
        !busyCall_.empty() && busyCall_ != words[0]) return std::nullopt;
    busyCall_ = *activity;
    if (!busyCall_.empty() || words[0] == "CQ") return std::nullopt;
  }
  if (!directedToUs(words[0], words[1])) return std::nullopt;
  busyCall_.clear();
  const auto& response = words[2];
  std::optional<int> next;
  if (state_ == QsoSequenceState::waitingForReport) {
    if (signalReport(response)) next = 2;
    // Some stations skip ahead and answer our grid with an R-report;
    // acknowledge it with RR73 as WSJT-X does.
    else if (acknowledgedReport(response)) next = 3;
  } else if (state_ == QsoSequenceState::waitingForRReport) {
    if (acknowledgedReport(response)) next = 3;
    else if (signalReport(response)) next = 2;
  } else if (state_ == QsoSequenceState::waitingForRoger) {
    if (contest_ && (response == "RRR" || response == "RR73" || response == "73")) {
      // Contest: the partner's RR73 ends the contact; no 73 goes out.
      busyCall_.clear();
      automatic_ = false;
      listening_ = false;
      state_ = QsoSequenceState::complete;
      return 4;
    }
    if (response == "RRR" || response == "RR73" || response == "73") next = 4;
    else if (signalReport(response)) next = 2;
  } else if (state_ == QsoSequenceState::waitingFor73) {
    if (response == "RR73" || response == "73") next = 4;
    else if (acknowledgedReport(response)) next = 3;
  }
  if (next) {
    if (*next != selectedMessage_ || attemptsExhausted_) completedAttempts_ = 0;
    if (listening_) { automatic_ = true; attemptsExhausted_ = false; }
    selectedMessage_ = *next;
    state_ = QsoSequenceState::awaitingTransmit;
  }
  return next;
}

void QsoSequencer::reset() {
  automatic_ = false;
  listening_ = false;
  attemptsExhausted_ = false;
  completedAttempts_ = 0;
  lastTransmitSlot_ = 0;
  lastReceiveSlot_ = -1;
  myCall_.clear();
  dxCall_.clear();
  busyCall_.clear();
  selectedMessage_ = -1;
  state_ = QsoSequenceState::idle;
}

std::string QsoSequencer::status() const {
  if (attemptsExhausted_) return listening_ ? "TX attempts exhausted · listening for replies" : "TX attempts exhausted";
  if (automatic_) {
    if (!busyCall_.empty())
      return "Auto QSO paused · " + dxCall_ + " working " + busyCall_;
    const char* phase = state_ == QsoSequenceState::awaitingTransmit ? "message ready" : "waiting for reply";
    return (dxCall_.empty() ? "Auto CQ · " : "Auto QSO · ") + std::string(phase) + " · attempt " +
        std::to_string(std::min(completedAttempts_ + (state_ == QsoSequenceState::awaitingTransmit ? 1 : 0), maximumAttempts_)) +
        "/" + std::to_string(maximumAttempts_);
  }
  // HALT (or anything else that stopped the sequence) leaves nothing pending:
  // say so rather than "waiting" for a reply that no longer advances it.
  const auto stopped = [this](const char* awaited) {
    return std::string("Stopped · no ") + awaited + (dxCall_.empty() ? "" : " from " + dxCall_);
  };
  if (!listening_) switch (state_) {
    case QsoSequenceState::waitingForReport: return stopped("report");
    case QsoSequenceState::waitingForRReport: return stopped("R-report");
    case QsoSequenceState::waitingForRoger: return stopped("RRR/RR73");
    case QsoSequenceState::waitingFor73: return stopped("73");
    default: break;
  }
  switch (state_) {
    case QsoSequenceState::callingCq: return "CQ stopped";
    case QsoSequenceState::idle: return "QSO idle";
    case QsoSequenceState::awaitingTransmit: return "Message ready";
    case QsoSequenceState::waitingForReport: return "Waiting for report";
    case QsoSequenceState::waitingForRReport: return "Waiting for R-report";
    case QsoSequenceState::waitingForRoger: return "Waiting for RRR/RR73";
    case QsoSequenceState::waitingFor73: return "Waiting for 73";
    case QsoSequenceState::complete: return "QSO complete";
  }
  return {};
}

bool QsoSequencer::directedToUs(const std::string& first,
                                const std::string& second) const {
  return sameCall(first, myCall_) && sameCall(second, dxCall_);
}

}  // namespace shdigi
