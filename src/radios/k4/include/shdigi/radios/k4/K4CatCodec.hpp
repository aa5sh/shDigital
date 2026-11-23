// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace shdigi::k4 {

struct CatToken {
  std::string raw;
  std::string command;
  std::string value;
};

class CatCodec {
 public:
  void append(std::string_view ascii);
  [[nodiscard]] std::vector<std::string> takeResponses();
  [[nodiscard]] static std::optional<CatToken> decodeToken(std::string_view response);
  void reset();

 private:
  std::string buffer_;
};

}  // namespace shdigi::k4
