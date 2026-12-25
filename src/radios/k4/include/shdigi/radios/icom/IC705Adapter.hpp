// SPDX-License-Identifier: GPL-3.0-or-later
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
      std::string_view receiverId, std::uint64_t frequencyHz,
      bool selectDataMode = true) const override;
};

[[nodiscard]] const IC705AdapterDescriptor& ic705AdapterDescriptor();
// Compatibility name for existing callers; waveform scheduling is radio neutral.
class IC705WaveformTransport : public IRadioWaveformTransport {
 public:
  [[nodiscard]] virtual bool setTransmitAlcLimit(double fraction) = 0;
};
// Optional transport injection supports deterministic UDP failure tests.
// RF power is selected by the operator on the radio.
// Passing enableTransmit=false creates an explicitly receive-only session.
using IC705DatagramWriter = std::function<qint64(
    QUdpSocket&, std::span<const std::uint8_t>, const QHostAddress&, std::uint16_t)>;
// Sends transmit audio on the audio channel's socket descriptor. Called from the
// audio thread, never the session's. Sets nativeError when the send fails.
using IC705AudioDatagramSender = std::function<qint64(
    qintptr descriptor, std::span<const std::uint8_t>, const QHostAddress&,
    std::uint16_t port, int& nativeError)>;
[[nodiscard]] std::unique_ptr<RadioEventSource> createIC705NetworkSession(
    IC705DatagramWriter writer = {}, bool enableTransmit = true,
    IC705AudioDatagramSender audioSender = {});

}  // namespace shdigi::icom
