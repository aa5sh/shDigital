// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QAudioFormat>
#include <QByteArray>
#include <span>
namespace shdigi::yaesu {
// Encode 12 kHz mono into the selected native channel, leaving other channels
// silent. previousSample preserves interpolation continuity between writes.
QByteArray encodeUsbOutputPcm(std::span<const float> samples,
    const QAudioFormat& format, int channel, float& previousSample);
}
