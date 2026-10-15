// SPDX-License-Identifier: Apache-2.0
#include "shdigi/radios/icom/IC705Adapter.hpp"

namespace shdigi::icom {
namespace {
class ReceiveOnlySession final : public RadioEventSource,
                                 public IRadioControl,
                                 public IRadioAudioSink {
 public:
  using RadioEventSource::RadioEventSource;
  [[nodiscard]] RadioConnectionState connectionState() const noexcept override {
    return state_;
  }
  void connectNetwork(std::string_view, std::uint16_t,
                      std::string_view) override {
    state_ = RadioConnectionState::error;
    emit connectionStateChanged(state_);
    emit failure(QStringLiteral(
        "IC-705 network transport is receive-only scaffolding and is not connected yet."));
  }
  void disconnect() override {
    state_ = RadioConnectionState::disconnected;
    emit connectionStateChanged(state_);
  }
  [[nodiscard]] bool setSecondaryReceiverEnabled(bool) override { return false; }
  [[nodiscard]] bool sendGuardedControl(std::string_view) override { return false; }
  [[nodiscard]] bool prepareTransmitEnvironment(TransmitEnvironment) override {
    return false;
  }
  [[nodiscard]] bool beginTransmitAudio(TransmitEnvironment, double) override {
    return false;
  }
  [[nodiscard]] bool sendTransmitAudio(
      TransmitEnvironment, std::span<const std::uint8_t>) override {
    return false;
  }
  void endTransmitAudio() override {}

 private:
  RadioConnectionState state_{RadioConnectionState::disconnected};
};
}  // namespace

std::string_view IC705AdapterDescriptor::id() const noexcept {
  return "icom.ic705";
}

std::string_view IC705AdapterDescriptor::displayName() const noexcept {
  return "Icom IC-705";
}

const RadioCapabilities& IC705AdapterDescriptor::capabilities() const noexcept {
  static const RadioCapabilities value{
      .receivers = {{.id = "main", .label = "Main", .role = ReceiverRole::main}},
      .independentReceiverTuning = false,
      .networkRxAudio = false,
      .networkTxAudio = false,
      .serialCat = false,
      .meters = false,
      .split = false,
      .fullDuplex = false,
      .voxTx = false,
      .txCalibration = TxCalibrationKind::liveRfMinimumAlc};
  return value;
}

RadioRoutePlan IC705AdapterDescriptor::buildRoutePlan(
    const RadioRouteSnapshot&, const TxRouteIntent&) const {
  return {.error = "IC-705 transmit routing is not enabled"};
}

bool IC705AdapterDescriptor::routeMatches(
    const RadioRouteSnapshot&, const TxRouteIntent&) const {
  return false;
}

RadioControlPlan IC705AdapterDescriptor::tuneReceiver(
    std::string_view, std::uint64_t) const {
  return {.error = "IC-705 CI-V tuning is not enabled"};
}

const IC705AdapterDescriptor& ic705AdapterDescriptor() {
  static const IC705AdapterDescriptor descriptor;
  return descriptor;
}

std::unique_ptr<RadioEventSource> createIC705NetworkSession() {
  return std::make_unique<ReceiveOnlySession>();
}

}  // namespace shdigi::icom
