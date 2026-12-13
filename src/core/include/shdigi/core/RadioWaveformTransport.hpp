// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/core/TxSafetyArbiter.hpp"
#include <span>
#include <string>

namespace shdigi {
enum class WaveformTransmitState { idle, negotiating, confirmingRoute, keying,
                                   streaming, stopping, complete, fault };
// A scheduled request is not evidence of PTT or samples reaching the radio.
// The transport owns native guards, bounded buffering, keying and RX restoration.
class IRadioWaveformTransport {
 public:
  virtual ~IRadioWaveformTransport() = default;
  virtual bool startTransmitWaveform(std::span<const float> samples,
      std::uint32_t sampleRate, double gain, const TxSafetySnapshot& requirements,
      std::int64_t slotEpochNanoseconds = 0, bool allowPartialStart = false) = 0;
  virtual bool waveformTransmitAvailable() const = 0;
  virtual bool receiveRestored() const = 0;
  virtual void haltTransmitWaveform() = 0;
  virtual bool setTransmitAudioGain(double gain) = 0;
  virtual void refreshTransmitClockHealth(bool healthy) = 0;
  virtual WaveformTransmitState transmitState() const = 0;
  virtual std::string transmitError() const = 0;
  virtual std::int64_t preparationLeadNanoseconds() const { return 750000000; }
  // Nonzero: generate FT waveforms at this audio frequency and set
  // TxSafetySnapshot::waveformAudioFrequencyHz; the radio shifts its dial.
  virtual std::uint32_t fakeItAudioFrequencyHz() const { return 0; }
  // Native preflight; an empty result means ready for route preparation.
  virtual std::string transmitReadiness(const TxSafetySnapshot&) const { return {}; }
};
} // namespace shdigi
