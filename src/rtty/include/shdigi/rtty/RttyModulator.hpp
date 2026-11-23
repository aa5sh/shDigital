// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace shdigi::rtty {

// Audio FSK (AFSK) RTTY transmit settings. Tones are in the transmit audio;
// on an upper-sideband data mode they become RF offsets above the dial.
struct RttyTxSettings {
  double markHz{2125.0};
  double spaceHz{2295.0};
  double baud{45.45};
  double stopBits{1.5};
  double amplitude{0.9};   // peak, 0..1
  int sampleRate{12000};
  double leadSeconds{0.5};  // steady mark before the first character
  double tailSeconds{0.2};  // steady mark after the last character
  bool unshiftOnSpace{true};
};

// Text as it will be sent: upper case, line breaks as CR LF, characters
// without a Baudot code removed, runs of spaces kept.
std::string prepareRttyText(std::string_view text);

// Number of 5-bit codes sent for prepared text, including the leading
// LTRS and any case shifts.
std::size_t rttyCodeCount(std::string_view prepared, bool unshiftOnSpace = true);

// Seconds needed to send prepared text, excluding lead and tail.
double rttyTextSeconds(std::string_view prepared, double baud = 45.45,
                       double stopBits = 1.5, bool unshiftOnSpace = true);

// Continuous-phase AFSK waveform: lead mark, LTRS, the text's codes framed
// with a start bit and stop bits, tail mark. Edges are ramped over 5 ms.
std::vector<float> rttyWaveform(std::string_view prepared, const RttyTxSettings& settings);

}  // namespace shdigi::rtty
