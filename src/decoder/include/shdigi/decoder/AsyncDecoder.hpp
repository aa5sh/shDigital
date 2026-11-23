// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/decoder/NativeDecoder.hpp"

#include <cstddef>
#include <future>
#include <memory>
#include <optional>

namespace shdigi {

class AsyncDecoder {
 public:
  explicit AsyncDecoder(std::size_t workerCount = 2,
                        std::size_t maximumQueuedWindows = 4);
  ~AsyncDecoder();

  AsyncDecoder(const AsyncDecoder&) = delete;
  AsyncDecoder& operator=(const AsyncDecoder&) = delete;

  [[nodiscard]] std::optional<std::future<DecodeBatch>> submit(
      DecodeRequest request);
  void shutdown();

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace shdigi
