// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4CatCodec.hpp"

#include <algorithm>
#include <cctype>

namespace shdigi::k4 {
namespace {
bool terminator(const char c) { return c == ';' || c == '\r' || c == '\n' || c == '>'; }
bool digits(std::string_view value) {
  return !value.empty() && std::ranges::all_of(value, [](unsigned char c) {
    return std::isdigit(c) != 0;
  });
}
}  // namespace

void CatCodec::append(const std::string_view ascii) {
  if (buffer_.size() + ascii.size() > 1'048'576) buffer_.clear();
  buffer_.append(ascii);
}

std::vector<std::string> CatCodec::takeResponses() {
  std::vector<std::string> responses;
  while (!buffer_.empty()) {
    if (buffer_.starts_with("TB")) {
      const bool extended = buffer_.size() >= 3 && buffer_[2] == '$';
      const std::size_t header = extended ? 6 : 5;
      const std::size_t offset = extended ? 4 : 3;
      if (buffer_.size() < header) break;
      const std::string_view lengthText(buffer_.data() + offset, 2);
      if (digits(lengthText)) {
        const auto bodyLength = static_cast<std::size_t>(std::stoi(std::string(lengthText)));
        const auto total = header + bodyLength + 1;
        if (buffer_.size() < total) break;
        responses.push_back(buffer_.substr(0, total));
        buffer_.erase(0, total);
        continue;
      }
    }
    const auto end = std::ranges::find_if(buffer_, terminator);
    if (end == buffer_.end()) break;
    const auto length = static_cast<std::size_t>(end - buffer_.begin()) + 1;
    responses.push_back(buffer_.substr(0, length));
    buffer_.erase(0, length);
  }
  return responses;
}

std::optional<CatToken> CatCodec::decodeToken(std::string_view response) {
  while (!response.empty() && std::isspace(static_cast<unsigned char>(response.front())))
    response.remove_prefix(1);
  while (!response.empty() && (std::isspace(static_cast<unsigned char>(response.back())) ||
                               terminator(response.back())))
    response.remove_suffix(1);
  if (response.size() < 2) return std::nullopt;
  std::size_t commandLength = 2;
  if (response.starts_with("MEDF") && response.size() >= 8) commandLength = 8;
  else if (response.starts_with("ME") && response.size() >= 6) commandLength = 6;
  else if (response.starts_with("PONG") || response.starts_with("NRS$") ||
           response.starts_with("#MP$") || response.starts_with("#NB$"))
    commandLength = 4;
  else if (response.starts_with("NRS") || response.starts_with("ACM") ||
           response.starts_with("ACS") || response.starts_with("ACT") ||
           response.starts_with("VGV") || response.starts_with("VGD") ||
           response.starts_with("ES0") || response.starts_with("ES1") ||
           response.starts_with("#MP") || response.starts_with("#AR") ||
           (response.starts_with("#NB") && !response.starts_with("#NBL")))
    commandLength = 3;
  else if (response.starts_with("#"))
    commandLength = std::min<std::size_t>(4, response.size());
  else if (response.starts_with("SI")) {
    const auto colon = response.find(':');
    if (colon != std::string_view::npos && colon > 1) commandLength = colon;
  }
  std::string command(response.substr(0, commandLength));
  std::string value(response.substr(
      commandLength + (response.starts_with("SI") &&
                       commandLength < response.size() &&
                       response[commandLength] == ':' ? 1 : 0)));
  if (!value.empty() && value.front() == '$') {
    command.push_back('$');
    value.erase(0, 1);
  }
  std::ranges::transform(command, command.begin(),
                         [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return CatToken{.raw = std::string(response),
                  .command = std::move(command),
                  .value = std::move(value)};
}

void CatCodec::reset() { buffer_.clear(); }

}  // namespace shdigi::k4
