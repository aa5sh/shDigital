// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/rtty/Baudot.hpp"
#include "shdigi/rtty/RttyDemodulator.hpp"
#include "shdigi/rtty/RttyModulator.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <string>
#include <vector>

namespace {

using shdigi::rtty::RttyDemodulator;
using shdigi::rtty::RttySettings;

void require(const bool condition, const std::string& message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

struct Noise {
  unsigned state{2024};
  double uniform() {
    state = state * 1664525u + 1013904223u;
    return (static_cast<double>(state >> 8) + 1.0) / 16777217.0;
  }
  double gaussian() {
    return std::sqrt(-2.0 * std::log(uniform())) * std::cos(2.0 * std::numbers::pi * uniform());
  }
};

struct Signal {
  double markHz{1585.0};
  double spaceHz{1415.0};
  double baud{45.45};
  double amplitude{0.1};
  double noise{0.0};
  double driftHzPerSecond{0.0};
};

// Continuous-phase AFSK: 1 s of mark idle, then start / 5 data / 1.5 stop
// per character, then 1 s of mark.
std::vector<float> modulate(const std::string& text, const Signal& signal, Noise& rng,
                            const double leadSeconds = 1.0) {
  constexpr double rate = RttyDemodulator::kInputRate;
  std::vector<bool> bits;  // one entry per sample: true = mark
  double carry = 0.0;
  const auto hold = [&](const bool mark, const double bitsLong) {
    carry += bitsLong * rate / signal.baud;
    const auto n = static_cast<long>(carry);
    carry -= static_cast<double>(n);
    bits.insert(bits.end(), static_cast<std::size_t>(n), mark);
  };
  hold(true, leadSeconds * signal.baud);
  for (const auto code : shdigi::rtty::encodeBaudot(text)) {
    hold(false, 1.0);
    for (int i = 0; i < 5; ++i) hold(((code >> i) & 1) != 0, 1.0);
    hold(true, 1.5);
  }
  hold(true, signal.baud);
  std::vector<float> out(bits.size());
  double phase = 0.0;
  for (std::size_t n = 0; n < bits.size(); ++n) {
    const double drift = signal.driftHzPerSecond * static_cast<double>(n) / rate;
    phase += 2.0 * std::numbers::pi * ((bits[n] ? signal.markHz : signal.spaceHz) + drift) / rate;
    out[n] = static_cast<float>(signal.amplitude * std::sin(phase) + signal.noise * rng.gaussian());
  }
  return out;
}

std::string demodulate(RttyDemodulator& demod, const std::vector<float>& audio) {
  std::string text;
  std::vector<shdigi::rtty::RttyText> chunks;
  for (std::size_t offset = 0; offset < audio.size(); offset += 240) {
    chunks.clear();
    const auto count = std::min<std::size_t>(240, audio.size() - offset);
    demod.process(std::span(audio).subspan(offset, count), chunks);
    for (const auto& chunk : chunks) text += chunk.text;
  }
  return text;
}

const std::string kMessage = "RYRYRY CQ CQ DE AA5SH AA5SH EM13 599 K";

void baudotTests() {
  const auto codes = shdigi::rtty::encodeBaudot("CQ DE AA5SH 599-73 TU/K?");
  shdigi::rtty::BaudotDecoder decoder;
  std::string text;
  for (const auto code : codes) text += decoder.decode(code);
  require(text == "CQ DE AA5SH 599-73 TU/K?", "Baudot round trip, got \"" + text + "\"");
  // Unshift-on-space: after a space the receiver is back in letters case.
  decoder.reset();
  text.clear();
  for (const auto code : {shdigi::rtty::kFigures, std::uint8_t{0x10}, std::uint8_t{0x04}, std::uint8_t{0x10}})
    text += decoder.decode(code);
  require(text == "5 T", "unshift on space, got \"" + text + "\"");
}

void cleanAndNoisy() {
  Noise rng;
  RttyDemodulator demod;
  auto text = demodulate(demod, modulate(kMessage, {}, rng));
  std::cout << "clean: \"" << text << "\"\n";
  require(text.find(kMessage) != std::string::npos, "clean RTTY must decode exactly");

  // About -3 dB SNR in a 3 kHz bandwidth.
  Signal noisy;
  noisy.noise = 0.1;
  RttyDemodulator noisyDemod;
  text = demodulate(noisyDemod, modulate(kMessage + " " + kMessage, noisy, rng));
  std::cout << "noisy: \"" << text << "\"\n";
  require(text.find("AA5SH") != std::string::npos, "noisy RTTY must still decode the callsign");
}

void reverseAndBaud() {
  Noise rng;
  Signal lsb;
  std::swap(lsb.markHz, lsb.spaceHz);  // mark below space
  RttySettings settings;
  settings.reverse = true;
  RttyDemodulator reversed(settings);
  auto text = demodulate(reversed, modulate(kMessage, lsb, rng));
  require(text.find(kMessage) != std::string::npos, "reverse must decode mark-low signals");
  RttyDemodulator normal;
  text = demodulate(normal, modulate(kMessage, lsb, rng));
  require(text.find("AA5SH") == std::string::npos, "normal sense must not decode a reversed signal");

  Signal fast;
  fast.baud = 75.0;
  settings = {};
  settings.baud = 75.0;
  RttyDemodulator fastDemod(settings);
  text = demodulate(fastDemod, modulate(kMessage, fast, rng));
  std::cout << "75 baud: \"" << text << "\"\n";
  require(text.find(kMessage) != std::string::npos, "75 baud must decode");
}

void tuning() {
  Noise rng;
  Signal offset;
  offset.markHz += 40.0;
  offset.spaceHz += 40.0;
  offset.noise = 0.03;
  const auto audio = modulate(kMessage + " " + kMessage, offset, rng);
  RttyDemodulator demod;
  // Prime the history with 1.5 s, then snap to the signal near 1500 Hz.
  std::vector<float> first(audio.begin(), audio.begin() + 18'000);
  static_cast<void>(demodulate(demod, first));
  const double found = demod.locate(1500.0, 75.0);
  std::cout << "located " << found << " Hz\n";
  require(std::abs(found - 1540.0) <= 3.0, "locate must find the FSK pair centre");
  RttySettings settings;
  settings.centerHz = found;
  demod.configure(settings);
  const auto text = demodulate(demod, std::vector<float>(audio.begin() + 18'000, audio.end()));
  require(text.find("AA5SH EM13") != std::string::npos, "decoding after locate");

  // Drift of 1 Hz/s from 1515 Hz must be followed by AFC.
  Signal drifting;
  drifting.markHz += 15.0;
  drifting.spaceHz += 15.0;
  drifting.driftHzPerSecond = 1.0;
  drifting.noise = 0.03;
  RttyDemodulator afc;
  std::string message;
  for (int i = 0; i < 4; ++i) message += kMessage + " ";
  const auto drifted = demodulate(afc, modulate(message, drifting, rng));
  std::cout << "afc: \"" << drifted.substr(drifted.size() > 80 ? drifted.size() - 80 : 0)
            << "\" centre " << afc.centerHz() << " Hz\n";
  require(afc.centerHz() > 1525.0, "AFC must follow the drifting signal");
  require(drifted.rfind("AA5SH EM13 599 K") != std::string::npos, "AFC must keep decoding");
}

void modulatorTests() {
  using namespace shdigi::rtty;
  require(prepareRttyText("cq de aa5sh\nk\r\n73\x01") == "CQ DE AA5SH\r\nK\r\n73",
          "prepare: upper case, CR LF line breaks, control characters dropped");
  require(prepareRttyText("a{b}c") == "ABC", "prepare: characters without Baudot are dropped");
  // LTRS + C + Q = 3 codes of 7.5 bits.
  require(rttyCodeCount("CQ") == 3, "code count includes the leading LTRS");
  require(std::abs(rttyTextSeconds("CQ") - 3 * 7.5 / 45.45) < 1e-9, "text duration");
  require(rttyCodeCount("A1A") == 6, "figures and letters shifts are counted");

  RttyTxSettings tx;
  tx.markHz = 1585.0;
  tx.spaceHz = 1415.0;
  tx.amplitude = 0.5;
  const auto wave = rttyWaveform(kMessage, tx);
  const double expected = (tx.leadSeconds + tx.tailSeconds + rttyTextSeconds(kMessage)) * 12000.0;
  require(std::abs(static_cast<double>(wave.size()) - expected) <= 2.0, "waveform length");
  float peak = 0.0F;
  for (const float s : wave) peak = std::max(peak, std::abs(s));
  require(peak <= 0.5F + 1e-6F && peak > 0.49F, "waveform peak follows the amplitude");
  require(std::abs(wave.front()) < 0.01F && std::abs(wave.back()) < 0.01F, "edges are ramped");

  // What the transmitter sends, the receiver decodes, in both senses.
  // A second of silence after the transmission lets the last character out.
  const auto padded = [](std::vector<float> audio) { audio.resize(audio.size() + 12000, 0.0F); return audio; };
  RttyDemodulator demod;
  auto text = demodulate(demod, padded(wave));
  std::cout << "modulator round trip: \"" << text << "\"\n";
  require(text.find(kMessage) != std::string::npos, "modulated RTTY must decode");
  std::swap(tx.markHz, tx.spaceHz);
  RttySettings reversed;
  reversed.reverse = true;
  RttyDemodulator reverseDemod(reversed);
  text = demodulate(reverseDemod, padded(rttyWaveform(kMessage, tx)));
  require(text.find(kMessage) != std::string::npos, "reversed tones decode with reverse on");

  tx.markHz = 7000.0;
  require(rttyWaveform("CQ", tx).empty(), "tones above Nyquist are refused");
}

void noiseOnly() {
  Noise rng;
  std::vector<float> audio(RttyDemodulator::kInputRate * 30);
  for (auto& sample : audio) sample = static_cast<float>(0.1 * rng.gaussian());
  RttyDemodulator demod;
  const auto text = demodulate(demod, audio);
  std::cout << "noise only: " << text.size() << " characters\n";
  require(text.size() <= 10, "the squelch must suppress characters from noise");
}

}  // namespace

int main() {
  baudotTests();
  cleanAndNoisy();
  reverseAndBaud();
  tuning();
  noiseOnly();
  modulatorTests();
  std::cout << "RTTY demodulator tests passed\n";
  return EXIT_SUCCESS;
}
