// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace shdigi::k4 {

using Bytes = std::vector<std::uint8_t>;

class FrameCodec {
 public:
  static constexpr std::size_t maximumPayloadLength{1'048'576};

  [[nodiscard]] static Bytes encode(std::span<const std::uint8_t> payload);
  void append(std::span<const std::uint8_t> bytes);
  [[nodiscard]] std::vector<Bytes> takeFrames();
  void reset();

 private:
  Bytes buffer_;
};

}  // namespace shdigi::k4
