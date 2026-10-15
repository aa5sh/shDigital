// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace shdigi {

enum class RadioConnectionState {
  disconnected,
  connecting,
  authenticating,
  initializing,
  ready,
  error
};

enum class TransmitEnvironment { noRfTest, onAir };

struct RadioPcmFrame {
  std::vector<float> main;
  std::vector<float> sub;
  std::int64_t firstSampleEpochNanoseconds{};
  std::uint32_t sampleRate{};
  std::uint32_t droppedPackets{};
  bool discontinuity{};
};

struct RadioTelemetryUpdate {
  std::optional<std::uint64_t> mainFrequencyHz;
  std::optional<std::uint64_t> subFrequencyHz;
  std::optional<int> mainMode;
  std::optional<int> subMode;
  std::optional<bool> splitEnabled;
  std::optional<bool> transmitting;
  std::optional<double> configuredPowerWatts;
  std::optional<bool> testModeEnabled;
  std::optional<int> mainSignalLevel;
  std::optional<int> subSignalLevel;
  std::optional<double> forwardPowerWatts;
  std::optional<int> alcLevel;
  std::optional<double> swr;
};

class IRadioControl {
 public:
  virtual ~IRadioControl() = default;
  [[nodiscard]] virtual RadioConnectionState connectionState() const noexcept = 0;
  virtual void connectNetwork(std::string_view host, std::uint16_t port,
                              std::string_view credential) = 0;
  virtual void disconnect() = 0;
  [[nodiscard]] virtual bool setSecondaryReceiverEnabled(bool enabled) = 0;
  [[nodiscard]] virtual bool sendGuardedControl(std::string_view command) = 0;
  [[nodiscard]] virtual bool prepareTransmitEnvironment(
      TransmitEnvironment environment) = 0;
};

class IRadioAudioSink {
 public:
  virtual ~IRadioAudioSink() = default;
  [[nodiscard]] virtual bool beginTransmitAudio(
      TransmitEnvironment environment, double maximumPowerWatts) = 0;
  [[nodiscard]] virtual bool sendTransmitAudio(
      TransmitEnvironment environment,
      std::span<const std::uint8_t> packet) = 0;
  virtual void endTransmitAudio() = 0;
};

}  // namespace shdigi
