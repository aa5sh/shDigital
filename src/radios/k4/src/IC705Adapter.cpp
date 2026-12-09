// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include "shdigi/radios/icom/IcomCivCodec.hpp"
#include <array>

namespace shdigi::icom {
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
      .networkRxAudio = true,
      .networkTxAudio = true,
      .serialCat = false,
      .meters = true,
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
    const std::string_view receiverId, const std::uint64_t frequencyHz,
    const bool selectDataMode) const {
  if (receiverId != "main" || frequencyHz < 100'000 || frequencyHz > 500'000'000)
    return {.error = "Invalid IC-705 receiver or frequency"};
  const auto frame = CivCodec::buildFrame(
      ic705Address, 0x05, CivCodec::encodeFrequency(frequencyHz));
  const std::array<std::uint8_t, 2> usbFilter{0x01, 0x01};
  const std::array<std::uint8_t, 3> dataFilter{0x06, 0x01, 0x01};
  const auto mode = CivCodec::buildFrame(ic705Address, 0x06, usbFilter);
  const auto data = CivCodec::buildFrame(ic705Address, 0x1a, dataFilter);
  const auto query = CivCodec::frequencyQuery(ic705Address);
  const auto modeQuery = CivCodec::modeQuery(ic705Address);
  const auto dataQuery = CivCodec::dataModeQuery(ic705Address);
  // Control plans contain adapter-native bytes, including embedded NULs.
  if (!selectDataMode)
    return {.commands = {std::string(frame.begin(), frame.end())},
            .confirmationQueries = {std::string(query.begin(), query.end())}};
  return {.commands = {std::string(frame.begin(), frame.end()),
                        std::string(mode.begin(), mode.end()),
                        std::string(data.begin(), data.end())},
          .confirmationQueries = {std::string(query.begin(), query.end()),
                                  std::string(modeQuery.begin(), modeQuery.end()),
                                  std::string(dataQuery.begin(), dataQuery.end())}};
}

const IC705AdapterDescriptor& ic705AdapterDescriptor() {
  static const IC705AdapterDescriptor descriptor;
  return descriptor;
}

}  // namespace shdigi::icom
