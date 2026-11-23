// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4DiscoveryCodec.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace shdigi::k4 {
namespace {
std::string trim(std::string_view input) {
  while (!input.empty() && std::isspace(static_cast<unsigned char>(input.front())))
    input.remove_prefix(1);
  while (!input.empty() && std::isspace(static_cast<unsigned char>(input.back())))
    input.remove_suffix(1);
  return std::string(input);
}
}  // namespace

std::string DiscoveryResponse::displayName() const {
  if (radioId.empty() || radioId == "0") return sourceAddress;
  return serialNumber.empty() ? radioId : radioId + " #" + serialNumber;
}

std::optional<DiscoveryResponse> DiscoveryCodec::decode(
    const std::string_view datagram, const std::string_view sourceAddress) {
  if (datagram.size() > 1024) return std::nullopt;
  const auto raw = trim(datagram);
  std::vector<std::string> fields;
  std::size_t start = 0;
  while (start <= raw.size()) {
    const auto separator = raw.find(':', start);
    fields.push_back(trim(std::string_view(raw).substr(
        start, separator == std::string::npos ? std::string::npos
                                             : separator - start)));
    if (separator == std::string::npos) break;
    start = separator + 1;
  }
  if (fields.size() < 3 || fields.size() > 4 || fields[0].size() < 2)
    return std::nullopt;
  std::string prefix = fields[0].substr(0, 2);
  std::ranges::transform(prefix, prefix.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (prefix != "k4") return std::nullopt;
  return DiscoveryResponse{.protocol = fields[0],
                           .radioId = fields[1],
                           .reportedAddress = fields[2],
                           .serialNumber = fields.size() == 4 ? fields[3] : "",
                           .sourceAddress = trim(sourceAddress),
                           .raw = raw};
}

}  // namespace shdigi::k4
