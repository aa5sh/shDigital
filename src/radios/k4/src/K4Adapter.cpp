// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4Adapter.hpp"
#include "shdigi/radios/k4/K4RoutePlan.hpp"

namespace shdigi::k4 {

std::string_view AdapterDescriptor::id() const noexcept { return "elecraft.k4"; }

std::string_view AdapterDescriptor::displayName() const noexcept {
  return "Elecraft K4";
}

const RadioCapabilities& AdapterDescriptor::capabilities() const noexcept {
  static const RadioCapabilities value{
      .receivers = {{.id = "main", .label = "Main / VFO A", .role = ReceiverRole::main},
                    {.id = "sub", .label = "Sub / VFO B", .role = ReceiverRole::sub}},
      .independentReceiverTuning = true,
      .networkRxAudio = true,
      .networkTxAudio = true,
      .serialCat = false,
      .meters = true,
      .split = true,
      .fullDuplex = false,
      .voxTx = false,
      .txCalibration = TxCalibrationKind::noRfAlcWindow};
  return value;
}

RadioRoutePlan AdapterDescriptor::buildRoutePlan(
    const RadioRouteSnapshot& snapshot,
    const TxRouteIntent& intent) const {
  return shdigi::k4::buildRoutePlan(snapshot, intent);
}

bool AdapterDescriptor::routeMatches(
    const RadioRouteSnapshot& telemetry,
    const TxRouteIntent& intent) const {
  return shdigi::k4::routeMatches(telemetry, intent);
}

RadioControlPlan AdapterDescriptor::tuneReceiver(
    const std::string_view receiverId,
    const std::uint64_t frequencyHz, const bool selectDataMode) const {
  const char vfo = receiverId == "main" ? 'A'
      : receiverId == "sub" ? 'B' : '\0';
  const auto command = frequencyCommand(vfo, frequencyHz);
  if (command.empty())
    return {.error = "Invalid K4 receiver or frequency"};
  if (!selectDataMode)
    return {.commands = {command}, .confirmationQueries = {vfo == 'A' ? "FA;" : "FB;"}};
  // MD6 restores the last DATA sub-mode (FSK D after RTTY); FT8/FT4 need
  // DATA A, so select it explicitly (DT0, valid once in DATA).
  return {.commands = {command, vfo == 'A' ? "MD6;" : "MD$6;", vfo == 'A' ? "DT0;" : "DT$0;"},
          .confirmationQueries = {vfo == 'A' ? "FA;" : "FB;",
                                  vfo == 'A' ? "MD;" : "MD$;",
                                  vfo == 'A' ? "DT;" : "DT$;"}};
}

const AdapterDescriptor& adapterDescriptor() {
  static const AdapterDescriptor descriptor;
  return descriptor;
}

}  // namespace shdigi::k4
