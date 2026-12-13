// SPDX-License-Identifier: GPL-3.0-or-later
// IC-705 CI-V answers that both the network and the USB session publish the
// same way.
#pragma once
#include "shdigi/core/RadioSession.hpp"
#include "shdigi/radios/icom/IcomCivCodec.hpp"
#include <optional>

namespace shdigi::icom {

// CW pitch (14 09) and RTTY mark/shift (1A 05 0050 / 0051), the radio's own
// receive tones. Returns false if the frame is not one of them; a tone frame
// with an out-of-range value returns true and leaves the update empty.
bool decodeIC705ToneSetting(const CivFrame& frame, RadioTelemetryUpdate& update);

// The app's normalized mode (K4 numbering) for an Icom mode byte and the DATA
// flag; nullopt for modes the app does not use. Also sets the RTTY flags:
// IC-705 RTTY works like LSB (space above mark in the audio), RTTY-R swaps.
std::optional<int> applyIC705Mode(std::uint8_t mode, bool dataMode, RadioTelemetryUpdate& update);

} // namespace shdigi::icom
