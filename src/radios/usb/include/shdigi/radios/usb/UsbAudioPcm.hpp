// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QAudioFormat>
#include <QByteArray>
#include <array>
#include <span>
namespace shdigi::usb {
// Encode 12 kHz mono into the selected native channel, leaving other channels
// silent; kAllChannels writes the same audio to every channel. previousSample
// preserves interpolation continuity between writes.
inline constexpr int kAllChannels = -1;
// 63-tap windowed sinc, 5 kHz cutoff at 48 kHz: the anti-alias filter before
// decimating USB capture by 4 to 12 kHz.
const std::array<double, 63>& decimationTaps48k();
QByteArray encodeUsbOutputPcm(std::span<const float> samples,
    const QAudioFormat& format, int channel, float& previousSample);
}
