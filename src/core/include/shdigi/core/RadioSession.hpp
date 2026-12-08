// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/CwKeying.hpp"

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
  // Icom's normalized 0–255 RF power setting, not a measurement in watts.
  std::optional<int> configuredPowerLevel;
  std::optional<bool> dataModeNetworkInput;
  std::optional<bool> testModeEnabled;
  std::optional<int> mainSignalLevel;
  std::optional<int> subSignalLevel;
  // Normalized S-meter reading: S9 = 0 dB; each S unit below S9 = -6 dB.
  std::optional<double> mainSignalDbAboveS9;
  std::optional<double> subSignalDbAboveS9;
  std::optional<double> forwardPowerWatts;
  std::optional<int> alcLevel;
  // Normalized Icom ALC reference (raw 120 = 1.0), separate from K4's 0–7.
  std::optional<double> alcFraction;
  std::optional<double> swr;
  std::optional<bool> dataModeUsbInput;
  std::optional<int> transmitReceiverIndex;
  // The radio's own CW sidetone pitch: where CW sits in the receive audio.
  std::optional<int> cwPitchHz;
  // The radio's RTTY tone settings. rttyRadioMode is true while the main
  // receiver is in the radio's own RTTY mode (K4 AFSK/FSK, Icom RTTY, FTX-1
  // RTTY-L/U); the mark tone then sits at rttyMarkHz in the receive audio and
  // the space tone rttyShiftHz above it (rttySpaceAboveMark) or below.
  std::optional<bool> rttyRadioMode;
  std::optional<int> rttyMarkHz;
  std::optional<int> rttyShiftHz;
  std::optional<bool> rttySpaceAboveMark;
  // K4 DATA sub-mode (DT): 0 DATA A, 1 AFSK A, 2 FSK D, 3 PSK D.
  std::optional<int> mainDataSubMode;
};

// One sweep of the radio's own panadapter / band scope, evenly spaced from
// lowHz to highHz (RF). Levels are in dB on the radio's own scale (dBm for
// the K4, scope units for Icom); displays range them themselves.
struct RadioPanadapterFrame {
  bool main{true};
  std::uint64_t lowHz{};
  std::uint64_t highHz{};
  std::vector<float> levelsDb;
};

// A model and a connection path are separate identities. USB has no credentials.
struct RadioConnectionOptions {
  std::string pathId{"network"};
  std::string host;
  std::uint16_t port{};
  std::string username;
  std::string credential;
  std::string serialPort;
  int baudRate{38400};
  std::string audioInputId;
  std::string audioOutputId;
  int outputChannel{0};
  int outputLatencyMilliseconds{0};
  int mainChannel{0};
  int subChannel{1};
};

class IRadioControl {
 public:
  virtual ~IRadioControl() = default;
  [[nodiscard]] virtual RadioConnectionState connectionState() const noexcept = 0;
  virtual void setNetworkUsername(std::string_view) {}
  virtual void connectNetwork(std::string_view host, std::uint16_t port,
                              std::string_view credential) = 0;
  // Compatibility bridge preserves both existing network implementations.
  [[nodiscard]] virtual bool connectRadio(const RadioConnectionOptions& options) {
    if (options.pathId != "network" || options.host.empty() ||
        !options.port || options.credential.empty()) return false;
    setNetworkUsername(options.username);
    connectNetwork(options.host, options.port, options.credential);
    return true;
  }
  virtual void disconnect() = 0;
  [[nodiscard]] virtual bool setSecondaryReceiverEnabled(bool enabled) = 0;
  [[nodiscard]] virtual bool sendGuardedControl(std::string_view command) = 0;
  [[nodiscard]] virtual bool prepareTransmitEnvironment(
      TransmitEnvironment environment) = 0;
};

// Sends CW text through the radio's own keyer: K4 "KY", Icom CI-V 0x17, or
// FTX-1 keyer memory. Text must already be encoded for cwDialect() and fit
// its chunk limit; implementations validate it and send nothing else.
class IRadioCwKeyer {
 public:
  virtual ~IRadioCwKeyer() = default;
  [[nodiscard]] virtual CwKeyerDialect cwDialect() const noexcept = 0;
  [[nodiscard]] virtual bool cwKeyerReady() const = 0;
  [[nodiscard]] virtual bool sendCwText(std::string_view encoded) = 0;
  // Stop sending and drop any text the radio still holds.
  virtual bool stopCw() = 0;
  [[nodiscard]] virtual bool setCwSpeed(int wpm) = 0;
  // Put the main receiver (VFO A) in CW and read the mode back.
  [[nodiscard]] virtual bool selectCwMode() = 0;
};

// Sends RTTY text through a radio's own FSK encoder (K4 "KY" in FSK D).
// Text is upper case ITA2 characters, at most 60 per call; "|" ends the
// transmission (EOT) once the text before it has been sent.
class IRadioRttyKeyer {
 public:
  virtual ~IRadioRttyKeyer() = default;
  [[nodiscard]] virtual bool rttyKeyerReady() const = 0;
  [[nodiscard]] virtual bool sendRttyText(std::string_view text) = 0;
  // Stop sending at once and return to receive.
  virtual bool stopRtty() = 0;
  // Return to receive (after the text should have been sent).
  virtual bool endRttyTransmit() = 0;
  [[nodiscard]] virtual bool setRttyBaud(double baud) = 0;
  // fsk: DATA mode with the FSK D sub-mode; otherwise back to DATA A.
  [[nodiscard]] virtual bool selectRttyMode(bool fsk) = 0;
};

class IRadioAudioSink {
 public:
  virtual ~IRadioAudioSink() = default;
  [[nodiscard]] virtual bool beginTransmitAudio(
      TransmitEnvironment environment) = 0;
  [[nodiscard]] virtual bool sendTransmitAudio(
      TransmitEnvironment environment,
      std::span<const std::uint8_t> packet) = 0;
  virtual void endTransmitAudio() = 0;
};

}  // namespace shdigi
