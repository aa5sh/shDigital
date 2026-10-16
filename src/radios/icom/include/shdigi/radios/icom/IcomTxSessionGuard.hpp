// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/core/TxSafetyArbiter.hpp"

#include <optional>
#include <string>

namespace shdigi::icom {

enum class TxSessionState { idle, negotiating, confirmingRoute, keying, streaming,
                            stopping, complete, fault };
enum class TxSessionAction { negotiate, queryRoute, key, forceReceive };

struct TxSessionObservation {
  TxSafetySnapshot safety;
  std::int64_t observedAtNanoseconds{-1};
  std::int64_t transmitStateAtNanoseconds{-1};
  std::uint64_t dialFrequencyHz{};
  bool usbData{};
  bool split{};
  bool networkInputConfirmed{};
  bool feedbackFresh{};
  double alcFraction{}, swr{1.0};
  double maximumAlcFraction{0.1};
  std::string readbackProblems;
};

// Protocol-independent control of one IC-705 transmission. Actions are intents,
// dispatched by the loopback integration path; normal app TX remains disabled.
// Every observation must include fresh readbacks of ALL its fields, not cached
// values stamped with the time of an unrelated CI-V response.
class TxSessionGuard {
 public:
  static constexpr std::int64_t confirmationTimeout{1'000'000'000};
  static constexpr std::int64_t freshnessLimit{2'500'000'000};
  static constexpr std::int64_t maximumTransmitDuration{15'000'000'000};

  [[nodiscard]] bool start(const TxSessionObservation& observation,
      std::size_t expectedPackets, std::int64_t nowNanoseconds);
  [[nodiscard]] std::optional<TxSessionAction> poll(
      const TxSessionObservation& observation, std::int64_t nowNanoseconds);
  // Valid only after this attempt's negotiate action, not a cached stream ACK.
  void negotiationReply(std::uint64_t attempt, bool accepted);
  [[nodiscard]] std::uint64_t attempt() const { return attempt_; }
  [[nodiscard]] bool authorizeAudio(const TxSessionObservation& observation,
                                     std::int64_t nowNanoseconds);
  void halt(std::int64_t nowNanoseconds);
  void finish(std::int64_t nowNanoseconds);
  void transportFailure(std::int64_t nowNanoseconds);
  [[nodiscard]] TxSessionState state() const { return state_; }
  [[nodiscard]] const std::string& error() const { return error_; }
  [[nodiscard]] bool shutdownUnconfirmed() const { return shutdownUnconfirmed_; }

 private:
  [[nodiscard]] bool clockValid(std::int64_t nowNanoseconds);
  [[nodiscard]] bool observationValid(const TxSessionObservation& observation,
      std::int64_t nowNanoseconds, bool allowTransmitting) const;
  void stop(std::int64_t nowNanoseconds, std::string error);
  TxSessionState state_{TxSessionState::idle};
  TxSafetyArbiter arbiter_;
  TxRouteIntent route_;
  std::size_t expectedPackets_{};
  std::size_t packetsSent_{};
  double maximumAlcFraction_{0.1};
  std::uint64_t attempt_{};
  std::optional<std::int64_t> lastNow_;
  std::int64_t deadline_{}, phaseStarted_{}, transmitDeadline_{}, nextStopAttempt_{};
  bool actionSent_{}, shutdownUnconfirmed_{};
  std::optional<bool> negotiated_;
  std::string error_;
};

}  // namespace shdigi::icom
