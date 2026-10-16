// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/core/RadioAdapter.hpp"
#include "shdigi/radios/RadioEventSource.hpp"
#include "shdigi/radios/icom/IcomTxSessionGuard.hpp"

#include <memory>
#include <functional>

class QUdpSocket;
class QHostAddress;

namespace shdigi::icom {

class IC705AdapterDescriptor final : public IRadioAdapterDescriptor {
 public:
  [[nodiscard]] std::string_view id() const noexcept override;
  [[nodiscard]] std::string_view displayName() const noexcept override;
  [[nodiscard]] const RadioCapabilities& capabilities() const noexcept override;
  [[nodiscard]] RadioRoutePlan buildRoutePlan(
      const RadioRouteSnapshot& snapshot,
      const TxRouteIntent& intent) const override;
  [[nodiscard]] bool routeMatches(
      const RadioRouteSnapshot& telemetry,
      const TxRouteIntent& intent) const override;
  [[nodiscard]] RadioControlPlan tuneReceiver(
      std::string_view receiverId,
      std::uint64_t frequencyHz) const override;
};

[[nodiscard]] const IC705AdapterDescriptor& ic705AdapterDescriptor();
class IC705WaveformTransport {
 public:
  virtual ~IC705WaveformTransport() = default;
  // Explicit partial starts retain the original slot epoch and skip elapsed
  // samples after PTT confirms. Ordinary scheduled starts retain the 100 ms limit.
  [[nodiscard]] virtual bool startTransmitWaveform(std::span<const float> samples,
      std::uint32_t sampleRate, double gain, const TxSafetySnapshot& requirements,
      std::int64_t audioStartEpochNanoseconds = 0,
      bool allowPartialStart = false) = 0;
  [[nodiscard]] virtual bool waveformTransmitAvailable() const = 0;
  [[nodiscard]] virtual bool receiveRestored() const = 0;
  virtual void haltTransmitWaveform() = 0;
  [[nodiscard]] virtual bool setTransmitAudioGain(double gain) = 0;
  [[nodiscard]] virtual bool setTransmitAlcLimit(double fraction) = 0;
  virtual void refreshTransmitClockHealth(bool healthy) = 0;
  [[nodiscard]] virtual TxSessionState transmitState() const = 0;
  [[nodiscard]] virtual std::string transmitError() const = 0;
};
// Optional transport injection supports deterministic UDP failure tests.
// RF power is selected by the operator on the radio.
// Passing enableTransmit=false creates an explicitly receive-only session.
using IC705DatagramWriter = std::function<qint64(
    QUdpSocket&, std::span<const std::uint8_t>, const QHostAddress&, std::uint16_t)>;
[[nodiscard]] std::unique_ptr<RadioEventSource> createIC705NetworkSession(
    IC705DatagramWriter writer = {}, bool enableTransmit = true);

}  // namespace shdigi::icom
