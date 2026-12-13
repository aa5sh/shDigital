// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomTxReadback.hpp"

#include <algorithm>
#include <cmath>

namespace shdigi::icom {

bool TxReadback::accept(const CivFrame& f, const std::int64_t now,
                        const std::uint8_t address) {
  if (now < 0 || f.source != address || f.destination != controllerAddress) return false;
  const auto& d = f.data;
  if ((f.command == 0x03 || f.command == 0x00) && d.size() == 5) {
    if (const auto hz = CivCodec::decodeFrequency(d)) {
      frequency_.set(*hz, now); return true;
    }
  } else if ((f.command == 0x04 || f.command == 0x01) && d.size() == 2 &&
             d[0] <= 0x23 && d[1] >= 1 && d[1] <= 3) {
    usb_.set(d[0] == 1, now); return true;
  } else if (f.command == 0x1a && d.size() == 3 && d[0] == 6 &&
             d[1] <= 1 && d[2] >= 1 && d[2] <= 3) {
    data_.set(d[1] == 1, now); return true;
  } else if (f.command == 0x0f && d.size() == 1 && d[0] <= 1) {
    split_.set(d[0] == 1, now); return true;
  } else if (f.command == 0x1c && d.size() == 2 && d[0] == 0 && d[1] <= 1) {
    transmitting_.set(d[1] == 1, now); return true;
  } else if (f.command == 0x14 && d.size() == 3 && d[0] == 0x0a) {
    if (const auto raw = CivCodec::decodeMeterValue(std::span(d).subspan(1))) {
      power_.set(*raw, now); return true;
    }
  } else if (f.command == 0x1a && d.size() == 4 && d[0] == 5 && d[1] == 1 &&
             d[2] == 0x19 && d[3] <= 3) {
    input_.set(d[3], now); return true;
  } else if (f.command == 0x15 && d.size() == 3) {
    if (const auto raw = CivCodec::decodeMeterValue(std::span(d).subspan(1))) {
      if (d[0] == 0x11) forwardPower_.set(*CivCodec::ic705ForwardPowerWatts(*raw), now);
      else if (d[0] == 0x12) swr_.set(*CivCodec::ic705Swr(*raw), now);
      else if (d[0] == 0x13) alc_.set(*CivCodec::ic705AlcFraction(*raw), now);
      else return false;
      return true;
    }
  }
  return false;
}

std::optional<int> TxReadback::powerLevel(const std::int64_t now) const {
  return power_.fresh(now) ? power_.value : std::nullopt;
}
std::optional<bool> TxReadback::networkInput(const std::int64_t now) const {
  if (!input_.fresh(now)) return std::nullopt;
  return *input_.value == requiredInput_;
}
std::optional<int> TxReadback::dataInput(const std::int64_t now) const {
  return input_.fresh(now) ? input_.value : std::nullopt;
}

std::optional<double> TxReadback::configuredPowerWatts(const std::int64_t now) const {
  const auto raw = powerLevel(now);
  return raw ? CivCodec::ic705ConfiguredPowerWatts(*raw) : std::nullopt;
}
std::optional<double> TxReadback::alcFraction(const std::int64_t now) const {
  return alc_.fresh(now) ? alc_.value : std::nullopt;
}
std::optional<double> TxReadback::swr(const std::int64_t now) const {
  return swr_.fresh(now) ? swr_.value : std::nullopt;
}
std::optional<double> TxReadback::forwardPowerWatts(const std::int64_t now) const {
  return forwardPower_.fresh(now) ? forwardPower_.value : std::nullopt;
}

TxSessionObservation TxReadback::observation(const TxSafetySnapshot& requirements,
                                            const std::int64_t now) const {
  TxSessionObservation o;
  o.safety = requirements;
  const auto describe = [&](const auto& reading, const char* name) {
    if (reading.fresh(now)) return;
    if (!o.readbackProblems.empty()) o.readbackProblems += ", ";
    o.readbackProblems += name;
    o.readbackProblems += reading.value ? " stale" : " missing";
  };
  describe(frequency_, "frequency");
  describe(usb_, "USB mode");
  describe(data_, "DATA mode");
  describe(split_, "split");
  describe(transmitting_, "PTT");
  describe(input_, "DATA input");
  describe(power_, "RF power setting");
  describe(alc_, "ALC");
  describe(swr_, "SWR");
  describe(forwardPower_, "forward power");
  o.safety.telemetryFresh = frequency_.fresh(now) && usb_.fresh(now) && data_.fresh(now) &&
      split_.fresh(now) && transmitting_.fresh(now) && input_.fresh(now) && power_.fresh(now);
  o.safety.radioTransmitting = transmitting_.value.value_or(true);
  o.transmitStateAtNanoseconds = transmitting_.at;
  o.dialFrequencyHz = frequency_.value.value_or(0);
  o.usbData = usb_.value.value_or(false) && data_.value.value_or(false);
  o.split = split_.value.value_or(true);
  o.networkInputConfirmed = input_.fresh(now) && input_.value == requiredInput_;
  o.feedbackFresh = alc_.fresh(now) && swr_.fresh(now) && forwardPower_.fresh(now);
  o.alcFraction = alc_.value.value_or(0);
  o.swr = swr_.value.value_or(1);
  o.safety.routeConfirmed = o.safety.telemetryFresh && o.usbData && !o.split &&
      o.dialFrequencyHz == requirements.route.dialFrequencyHz;
  // Use only this radio's independently fresh power reading. The shared
  // snapshot stores whole watts; it imposes no RF power ceiling.
  const auto watts = configuredPowerWatts(now);
  o.safety.powerFresh = watts.has_value();
  o.safety.powerWatts = watts ? static_cast<std::uint32_t>(std::ceil(*watts)) : 0;
  if (o.safety.telemetryFresh)
    o.observedAtNanoseconds = std::min({frequency_.at, usb_.at, data_.at, split_.at,
                                       transmitting_.at, input_.at, power_.at});
  return o;
}

}  // namespace shdigi::icom
