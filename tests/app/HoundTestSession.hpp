// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/core/RadioWaveformTransport.hpp"
#include "shdigi/radios/RadioEventSource.hpp"
#include "shdigi/radios/icom/IcomTxReadback.hpp"
#include "shdigi/radios/k4/K4RoutePlan.hpp"

#include <QList>
#include <QStringList>

#include <cmath>

// No sockets or RF. K4 uses the production packet/scheduler path; IC-705 uses
// the production waveform orchestration with a controllable native transport.
class HoundTestSession : public shdigi::RadioEventSource,
                         public shdigi::IRadioControl,
                         public shdigi::IRadioAudioSink {
 public:
  bool ready{true};
  int packets{}, starts{}, stops{}, prepares{};
  shdigi::RadioConnectionState connectionState() const noexcept override {
    return ready ? shdigi::RadioConnectionState::ready
                 : shdigi::RadioConnectionState::disconnected;
  }
  void connectNetwork(std::string_view, std::uint16_t,
                      std::string_view) override {
    ready = true;
  }
  void disconnect() override {
    ready = false;
    emit connectionStateChanged(connectionState());
  }
  bool setSecondaryReceiverEnabled(bool) override { return true; }
  bool sendGuardedControl(std::string_view) override { return true; }
  bool prepareTransmitEnvironment(shdigi::TransmitEnvironment) override {
    ++prepares;
    return ready;
  }
  bool beginTransmitAudio(shdigi::TransmitEnvironment) override {
    ++starts;
    return ready;
  }
  bool sendTransmitAudio(shdigi::TransmitEnvironment,
                         std::span<const std::uint8_t>) override {
    ++packets;
    return ready;
  }
  void endTransmitAudio() override { ++stops; }
};
class HoundTestWaveformSession final
    : public HoundTestSession,
      public shdigi::IRadioWaveformTransport,
      public shdigi::icom::IC705TxPreflightSource {
 public:
  shdigi::WaveformTransmitState state{shdigi::WaveformTransmitState::idle};
  shdigi::TxSafetySnapshot lastSafety;
  std::int64_t lastEpoch{};
  bool partial{}, restored{true}, outputAvailable{true};
  bool startTransmitWaveform(std::span<const float> samples, std::uint32_t rate,
                             double, const shdigi::TxSafetySnapshot& safety,
                             std::int64_t epoch, bool allowPartial) override {
    if (samples.empty() || rate != 12000) return false;
    lastSafety = safety;
    lastEpoch = epoch;
    partial = allowPartial;
    ++starts;
    state = shdigi::WaveformTransmitState::streaming;
    return true;
  }
  bool waveformTransmitAvailable() const override { return ready && outputAvailable; }
  bool receiveRestored() const override { return restored; }
  void haltTransmitWaveform() override {
    ++stops;
    state = shdigi::WaveformTransmitState::complete;
  }
  bool setTransmitAudioGain(double) override { return true; }
  void refreshTransmitClockHealth(bool healthy) override {
    if (!healthy) state = shdigi::WaveformTransmitState::fault;
  }
  shdigi::WaveformTransmitState transmitState() const override { return state; }
  std::string transmitError() const override { return {}; }
  shdigi::icom::TxSessionObservation transmitObservation(
      const shdigi::TxSafetySnapshot& safety) const override {
    auto actual = safety;
    actual.routeConfirmed = true;
    actual.telemetryFresh = true;
    actual.powerFresh = true;
    return {.safety = actual,
            .dialFrequencyHz = safety.route.dialFrequencyHz,
            .usbData = true,
            .networkInputConfirmed = true,
            .feedbackFresh = true};
  }
};
// A K4-like session whose CW keyer records what it is asked to send.
class CwTestSession final : public HoundTestSession, public shdigi::IRadioCwKeyer {
 public:
  shdigi::CwKeyerDialect dialect{shdigi::CwKeyerDialect::elecraftK4};
  QStringList sent;
  QList<int> speeds;
  int stops{}, modeSelects{};
  shdigi::CwKeyerDialect cwDialect() const noexcept override { return dialect; }
  bool cwKeyerReady() const override { return ready; }
  bool sendCwText(std::string_view encoded) override {
    if (!ready || !shdigi::cwTextAllowed(dialect, encoded)) return false;
    sent << QString::fromLatin1(encoded.data(), static_cast<qsizetype>(encoded.size()));
    return true;
  }
  bool stopCw() override { ++stops; return true; }
  bool setCwSpeed(int wpm) override { speeds << wpm; return ready; }
  bool selectCwMode() override { ++modeSelects; return ready; }
};
// A K4-like session whose FSK encoder records what it is asked to send.
class RttyTestSession final : public HoundTestSession, public shdigi::IRadioRttyKeyer {
 public:
  QStringList sent;
  QList<double> bauds;
  int rttyStops{}, ends{}, fskSelects{}, dataASelects{};
  bool rttyKeyerReady() const override { return ready; }
  bool sendRttyText(std::string_view text) override {
    if (!ready || !shdigi::k4::rttyTextAllowed(text)) return false;
    sent << QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
    return true;
  }
  bool stopRtty() override { ++rttyStops; return true; }
  bool endRttyTransmit() override { ++ends; return true; }
  bool setRttyBaud(double baud) override {
    bauds << baud;
    return ready && (std::abs(baud - 45.45) < 0.1 || std::abs(baud - 75.0) < 0.1);
  }
  bool selectRttyMode(bool fsk) override {
    ++(fsk ? fskSelects : dataASelects);
    return ready;
  }
};
