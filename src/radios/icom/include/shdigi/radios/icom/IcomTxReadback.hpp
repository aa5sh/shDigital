// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/icom/IcomCivCodec.hpp"
#include "shdigi/radios/icom/IcomTxSessionGuard.hpp"

namespace shdigi::icom {

// IC-705 DATA MOD (CI-V 1A 05 01 19): 0 MIC, 1 USB, 2 MIC,USB, 3 WLAN.
inline constexpr int dataInputUsb = 1;
inline constexpr int dataInputWlan = 3;

// Per-field timestamps prevent unrelated CI-V traffic from renewing TX guards.
class TxReadback {
 public:
  // The DATA MOD input this path transmits from: WLAN for the network path,
  // USB for the USB path.
  explicit TxReadback(int requiredDataInput = dataInputWlan) : requiredInput_(requiredDataInput) {}
  [[nodiscard]] bool accept(const CivFrame& frame, std::int64_t nowNanoseconds,
                             std::uint8_t radioAddress = ic705Address);
  void reset() { *this = TxReadback{requiredInput_}; }
  // The raw DATA MOD setting, when fresh.
  [[nodiscard]] std::optional<int> dataInput(std::int64_t nowNanoseconds) const;
  [[nodiscard]] std::optional<int> powerLevel(std::int64_t nowNanoseconds) const;
  [[nodiscard]] std::optional<double> configuredPowerWatts(std::int64_t nowNanoseconds) const;
  [[nodiscard]] std::optional<double> alcFraction(std::int64_t nowNanoseconds) const;
  [[nodiscard]] std::optional<double> swr(std::int64_t nowNanoseconds) const;
  [[nodiscard]] std::optional<double> forwardPowerWatts(std::int64_t nowNanoseconds) const;
  // True when DATA MOD is this path's required input.
  [[nodiscard]] std::optional<bool> networkInput(std::int64_t nowNanoseconds) const;
  [[nodiscard]] TxSessionObservation observation(const TxSafetySnapshot& requirements,
                                                std::int64_t nowNanoseconds) const;

 private:
  template<typename T> struct Reading {
    std::optional<T> value;
    std::int64_t at{-1};
    [[nodiscard]] bool fresh(std::int64_t now) const {
      return value.has_value() && at >= 0 && now >= at &&
          now - at <= TxSessionGuard::freshnessLimit;
    }
    void set(T next, std::int64_t now) { value = next; at = now; }
  };
  Reading<std::uint64_t> frequency_;
  Reading<bool> usb_, data_, split_, transmitting_;
  Reading<int> input_;
  int requiredInput_{dataInputWlan};
  Reading<int> power_;
  Reading<double> alc_, swr_, forwardPower_;
};

// Read-only access for preflight integration; cannot negotiate, key, or send audio.
class IC705TxPreflightSource {
 public:
  virtual ~IC705TxPreflightSource() = default;
  [[nodiscard]] virtual TxSessionObservation transmitObservation(
      const TxSafetySnapshot& requirements) const = 0;
};

}  // namespace shdigi::icom
