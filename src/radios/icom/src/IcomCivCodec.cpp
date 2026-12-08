// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomCivCodec.hpp"

#include <algorithm>
#include <array>

namespace shdigi::icom {
namespace {
struct MeterPoint { int raw; double value; };
std::optional<double> meterValue(int raw, std::span<const MeterPoint> points) {
  if (raw < 0 || raw > 255) return std::nullopt;
  for (std::size_t i = 1; i < points.size(); ++i) {
    if (raw > points[i].raw) continue;
    const auto& low = points[i - 1];
    const auto& high = points[i];
    return low.value + (raw - low.raw) * (high.value - low.value) / (high.raw - low.raw);
  }
  return points.back().value;
}
}  // namespace

void CivCodec::append(const std::span<const std::uint8_t> bytes) {
  buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

std::optional<CivFrame> CivCodec::takeFrame() {
  const std::array<std::uint8_t, 2> preamble{0xfe, 0xfe};
  const auto start = std::search(buffer_.begin(), buffer_.end(),
                                 preamble.begin(), preamble.end());
  if (start == buffer_.end()) {
    if (buffer_.size() > 1) buffer_.erase(buffer_.begin(), buffer_.end() - 1);
    return std::nullopt;
  }
  if (start != buffer_.begin()) buffer_.erase(buffer_.begin(), start);
  if (buffer_.size() < 6) return std::nullopt;
  const auto end = std::find(buffer_.begin() + 4, buffer_.end(), 0xfd);
  if (end == buffer_.end()) return std::nullopt;
  CivFrame frame{.destination = buffer_[2],
                 .source = buffer_[3],
                 .command = buffer_[4],
                 .data = Bytes(buffer_.begin() + 5, end)};
  buffer_.erase(buffer_.begin(), end + 1);
  return frame;
}

void CivCodec::reset() { buffer_.clear(); }

Bytes CivCodec::buildFrame(const std::uint8_t destination,
                           const std::uint8_t command,
                           const std::span<const std::uint8_t> data) {
  Bytes result{0xfe, 0xfe, destination, controllerAddress, command};
  result.insert(result.end(), data.begin(), data.end());
  result.push_back(0xfd);
  return result;
}

Bytes CivCodec::frequencyQuery(const std::uint8_t destination) {
  return buildFrame(destination, 0x03);
}
Bytes CivCodec::transmitStateQuery(const std::uint8_t destination) {
  const std::array<std::uint8_t, 1> data{0x00};
  return buildFrame(destination, 0x1c, data);
}
Bytes CivCodec::splitQuery(const std::uint8_t destination) {
  return buildFrame(destination, 0x0f);
}
Bytes CivCodec::configuredPowerQuery(const std::uint8_t destination) {
  return buildFrame(destination, 0x14, Bytes{0x0a});
}
Bytes CivCodec::dataInputQuery(const std::uint8_t destination) {
  return buildFrame(destination, 0x1a, Bytes{0x05, 0x01, 0x19});
}
Bytes CivCodec::modeQuery(const std::uint8_t destination) {
  return buildFrame(destination, 0x04);
}
Bytes CivCodec::dataModeQuery(const std::uint8_t destination) {
  const std::array<std::uint8_t, 1> data{0x06};
  return buildFrame(destination, 0x1a, data);
}
Bytes CivCodec::meterQuery(const std::uint8_t destination,
                           const std::uint8_t selector) {
  const std::array<std::uint8_t, 1> data{selector};
  return buildFrame(destination, 0x15, data);
}

Bytes CivCodec::encodeFrequency(std::uint64_t frequencyHz,
                                const std::size_t byteCount) {
  if (byteCount == 0 || byteCount > 6) return {};
  Bytes result;
  result.reserve(byteCount);
  for (std::size_t index = 0; index < byteCount; ++index) {
    const auto low = frequencyHz % 10;
    frequencyHz /= 10;
    const auto high = frequencyHz % 10;
    frequencyHz /= 10;
    result.push_back(static_cast<std::uint8_t>(low | (high << 4U)));
  }
  return frequencyHz == 0 ? result : Bytes{};
}

std::optional<std::uint64_t> CivCodec::decodeFrequency(
    const std::span<const std::uint8_t> data) {
  if (data.empty() || data.size() > 6) return std::nullopt;
  std::uint64_t value = 0;
  std::uint64_t place = 1;
  for (const auto byte : data) {
    const auto low = byte & 0x0fU;
    const auto high = (byte >> 4U) & 0x0fU;
    if (low > 9 || high > 9) return std::nullopt;
    value += low * place;
    place *= 10;
    value += high * place;
    place *= 10;
  }
  return value;
}

std::optional<double> CivCodec::ic705SignalDbAboveS9(const int raw) {
  if (raw < 0 || raw > 255) return std::nullopt;
  // Approximate IC-705 calibration, shared with IC-7300 in Hamlib's
  // rigs/icom/ic7300.c: raw 90 = S7, raw 120 = S9. These are protocol
  // calibration points, not a measurement of absolute received power.
  struct Point { int raw; double db; };
  constexpr Point points[] = {{0, -54}, {10, -48}, {30, -36}, {60, -24},
                              {90, -12}, {120, 0}, {241, 64}};
  for (std::size_t i = 1; i < std::size(points); ++i) {
    if (raw > points[i].raw) continue;
    const auto& low = points[i - 1];
    const auto& high = points[i];
    return low.db + (raw - low.raw) * (high.db - low.db) / (high.raw - low.raw);
  }
  return points[std::size(points) - 1].db;
}

std::optional<double> CivCodec::ic705ConfiguredPowerWatts(const int raw) {
  if (raw < 0 || raw > 255) return std::nullopt;
  // The radio setting is an integer percentage of 10 W. Both BCD values
  // 127 and 128 represent the displayed 50% setting, not a 5.02 W setting.
  // Battery operation caps the setting at 50%; it does not rescale it.
  const auto percent = (raw * 100 + 127) / 255;
  return percent / 10.0;
}

std::optional<double> CivCodec::ic705Swr(int raw) {
  // IC-705 calibration points shared with IC-7300 in Hamlib's ic7300.c.
  constexpr MeterPoint points[] = {{0,1}, {48,1.5}, {80,2}, {120,3}, {240,6}};
  return meterValue(raw, points);
}
std::optional<double> CivCodec::ic705AlcFraction(int raw) {
  if (raw < 0 || raw > 255) return std::nullopt;
  // Raw 120 is Hamlib's calibrated full-scale reference, not K4 ALC 4–5.
  return raw / 120.0;
}
std::optional<double> CivCodec::ic705ForwardPowerWatts(int raw) {
  constexpr MeterPoint points[] = {{0,0}, {21,0.5}, {43,1}, {65,1.5}, {83,2},
      {95,2.5}, {105,3}, {114,3.5}, {124,4}, {143,5}, {183,7.5}, {213,10}, {255,12}};
  return meterValue(raw, points);
}

std::optional<int> CivCodec::decodeMeterValue(
    const std::span<const std::uint8_t> data) {
  if (data.size() != 2 || (data[0] & 0xf0U) != 0) return std::nullopt;
  const int value = (data[0] & 0x0fU) * 100 +
      ((data[1] >> 4U) & 0x0fU) * 10 + (data[1] & 0x0fU);
  if ((data[0] & 0x0fU) > 2 || ((data[1] >> 4U) & 0x0fU) > 9 ||
      (data[1] & 0x0fU) > 9 || value > 255)
    return std::nullopt;
  return value;
}

void ScopeAssembler::reset() {
  lowHz_.reset();
  highHz_.reset();
  expected_ = next_ = 0;
  levels_.clear();
}

std::optional<RadioPanadapterFrame> ScopeAssembler::accept(const CivFrame& frame) {
  const auto& d = frame.data;
  if (frame.command != 0x27 || d.size() < 4 || d[0] != 0x00) return std::nullopt;
  const auto bcd = [](std::uint8_t b) -> int {
    if ((b >> 4) > 9 || (b & 0x0f) > 9) return -1;
    return (b >> 4) * 10 + (b & 0x0f);
  };
  const int division = bcd(d[2]);
  const int divisions = bcd(d[3]);
  if (division < 1 || divisions < 1 || division > divisions) {
    reset();
    return std::nullopt;
  }
  std::size_t waveform = 4;
  if (division == 1) {
    reset();
    if (d.size() < 16 || d[4] > 1 || d[15] != 0) return std::nullopt;
    const auto first = CivCodec::decodeFrequency(std::span(d).subspan(5, 5));
    const auto second = CivCodec::decodeFrequency(std::span(d).subspan(10, 5));
    if (!first || !second) return std::nullopt;
    if (d[4] == 0) {
      if (*second == 0 || *second >= *first) return std::nullopt;
      lowHz_ = *first - *second;
      highHz_ = *first + *second;
    } else {
      if (*second <= *first) return std::nullopt;
      lowHz_ = *first;
      highHz_ = *second;
    }
    expected_ = divisions;
    waveform = 16;
  } else if (!lowHz_ || division != next_ || divisions != expected_) {
    reset();
    return std::nullopt;
  }
  for (auto i = waveform; i < d.size(); ++i)
    levels_.push_back(static_cast<float>(std::min<std::uint8_t>(d[i], 160)));
  next_ = division + 1;
  if (division != expected_ || levels_.size() < 16) return std::nullopt;
  RadioPanadapterFrame result{.main = true, .lowHz = *lowHz_, .highHz = *highHz_,
                              .levelsDb = std::move(levels_)};
  reset();
  return result;
}

}  // namespace shdigi::icom
