// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IC705CivTelemetry.hpp"
#include <cmath>

namespace shdigi::icom {

// IC-705 CI-V Reference Guide: 14 09 CW pitch 0000-0255 = 300-900 Hz;
// 1A 05 0050 RTTY mark 1275/1615/2125 Hz; 1A 05 0051 shift 170/200/425 Hz.
bool decodeIC705ToneSetting(const CivFrame& frame, RadioTelemetryUpdate& update) {
  const auto bcd = [](std::uint8_t b) { return (b >> 4) * 10 + (b & 0x0f); };
  const auto& d = frame.data;
  if (frame.command == 0x14 && d.size() == 3 && d[0] == 0x09) {
    const int level = bcd(d[1]) * 100 + bcd(d[2]);
    if (level <= 255)
      update.cwPitchHz = static_cast<int>(std::lround((300.0 + level * 600.0 / 255.0) / 5.0) * 5);
    return true;
  }
  if (frame.command == 0x1a && d.size() == 4 && d[0] == 0x05 && d[1] == 0x00 && d[2] == 0x50) {
    static constexpr int marks[] = {1275, 1615, 2125};
    if (d[3] <= 2) update.rttyMarkHz = marks[d[3]];
    return true;
  }
  if (frame.command == 0x1a && d.size() == 4 && d[0] == 0x05 && d[1] == 0x00 && d[2] == 0x51) {
    static constexpr int shifts[] = {170, 200, 425};
    if (d[3] <= 2) update.rttyShiftHz = shifts[d[3]];
    return true;
  }
  return false;
}

std::optional<int> applyIC705Mode(const std::uint8_t mode, const bool dataMode,
                                  RadioTelemetryUpdate& update) {
  std::optional<int> normalized;
  if (mode == 0) normalized = 1;
  else if (mode == 1) normalized = dataMode ? 6 : 2;
  else if (mode == 2) normalized = 5;
  else if (mode == 3) normalized = 3;
  else if (mode == 4) normalized = 6;
  else if (mode == 5) normalized = 4;
  else if (mode == 7) normalized = 7;  // CW-R
  else if (mode == 8) normalized = 6;  // RTTY-R
  if (normalized) update.mainMode = *normalized;
  update.rttyRadioMode = mode == 4 || mode == 8;
  if (mode == 4 || mode == 8) update.rttySpaceAboveMark = mode == 4;
  return normalized;
}

} // namespace shdigi::icom
