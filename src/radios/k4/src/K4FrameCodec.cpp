// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4FrameCodec.hpp"

#include <algorithm>
#include <array>

namespace shdigi::k4 {
namespace {
constexpr std::array<std::uint8_t, 4> startMarker{0xfe, 0xfd, 0xfc, 0xfb};
constexpr std::array<std::uint8_t, 4> endMarker{0xfb, 0xfc, 0xfd, 0xfe};
}  // namespace

Bytes FrameCodec::encode(const std::span<const std::uint8_t> payload) {
  if (payload.size() > maximumPayloadLength) return {};
  Bytes frame;
  frame.reserve(payload.size() + 12);
  frame.insert(frame.end(), startMarker.begin(), startMarker.end());
  const auto length = static_cast<std::uint32_t>(payload.size());
  frame.push_back(static_cast<std::uint8_t>(length >> 24));
  frame.push_back(static_cast<std::uint8_t>(length >> 16));
  frame.push_back(static_cast<std::uint8_t>(length >> 8));
  frame.push_back(static_cast<std::uint8_t>(length));
  frame.insert(frame.end(), payload.begin(), payload.end());
  frame.insert(frame.end(), endMarker.begin(), endMarker.end());
  return frame;
}

void FrameCodec::append(const std::span<const std::uint8_t> bytes) {
  if (bytes.empty()) return;
  if (buffer_.size() + bytes.size() > maximumPayloadLength + 12) buffer_.clear();
  buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

std::vector<Bytes> FrameCodec::takeFrames() {
  std::vector<Bytes> frames;
  while (true) {
    const auto start = std::search(buffer_.begin(), buffer_.end(),
                                   startMarker.begin(), startMarker.end());
    if (start == buffer_.end()) {
      if (buffer_.size() > 3) buffer_.erase(buffer_.begin(), buffer_.end() - 3);
      break;
    }
    buffer_.erase(buffer_.begin(), start);
    if (buffer_.size() < 8) break;
    const auto length = (static_cast<std::uint32_t>(buffer_[4]) << 24) |
                        (static_cast<std::uint32_t>(buffer_[5]) << 16) |
                        (static_cast<std::uint32_t>(buffer_[6]) << 8) |
                        static_cast<std::uint32_t>(buffer_[7]);
    if (length > maximumPayloadLength) {
      buffer_.erase(buffer_.begin(), buffer_.begin() + 4);
      continue;
    }
    const auto total = static_cast<std::size_t>(length) + 12;
    if (buffer_.size() < total) break;
    if (!std::equal(endMarker.begin(), endMarker.end(), buffer_.begin() + total - 4)) {
      buffer_.erase(buffer_.begin(), buffer_.begin() + 4);
      continue;
    }
    frames.emplace_back(buffer_.begin() + 8, buffer_.begin() + 8 + length);
    buffer_.erase(buffer_.begin(), buffer_.begin() + total);
  }
  return frames;
}

void FrameCodec::reset() { buffer_.clear(); }

}  // namespace shdigi::k4
