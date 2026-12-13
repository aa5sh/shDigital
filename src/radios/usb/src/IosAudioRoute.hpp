// SPDX-License-Identifier: GPL-3.0-or-later
// iPadOS audio routing for USB radios. Qt lists a single output on iPadOS (the
// system's current route), so the app must make sure that route is the radio's
// codec before keying.
//
// iPadOS presents a radio's class-compliant codec as a wired headset (FTX-1:
// input "USB Audio Device" [MicrophoneWired], output "USB Audio Device"
// [Headphones]). The radio is therefore the wired input in use, and its output
// is the output port with the same name.
#pragma once
#include <QString>

namespace shdigi::usb::ios {

struct AudioRoute {
  bool radioInput{};    // current input is a wired/USB port
  bool radioOutput{};   // an output port has the same name as that input
  float outputVolume{}; // iPadOS system volume (0-1), applied to the codec output
  // Category, options, volume, available inputs and the current route.
  QString description;
};

AudioRoute currentAudioRoute();

// Selects the radio's wired input (iPadOS routes the same device's output with
// it) and clears any speaker override. nameHint is the input name Qt reports;
// it decides between several wired devices.
bool preferRadioAudioRoute(const QString& nameHint, QString& error);

// Asks iPadOS for short hardware audio blocks so a device that pulls large
// blocks cannot drain the transmit queue between writes.
void requestIoBufferDuration(double seconds);
void requestSampleRate(double hz);

} // namespace shdigi::usb::ios
