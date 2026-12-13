// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioAdapter.hpp"
#include "shdigi/radios/RadioEventSource.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace shdigi {

class RadioAdapterRegistry {
 public:
  using SessionFactory =
      std::function<std::unique_ptr<RadioEventSource>()>;

  // One radio can have several connection paths (IC-705 network and USB);
  // each path has its own factory. Registering a path twice fails.
  bool registerAdapter(const IRadioAdapterDescriptor& descriptor,
                       SessionFactory factory, std::string pathId = "network");
  [[nodiscard]] const IRadioAdapterDescriptor& descriptor(
      std::string_view id) const;
  // An empty pathId selects the radio's first registered path.
  [[nodiscard]] std::unique_ptr<RadioEventSource> createSession(
      std::string_view id, std::string_view pathId = {}) const;
  [[nodiscard]] bool supportsPath(std::string_view id, std::string_view pathId) const;
  [[nodiscard]] std::optional<std::string> idForDisplayName(
      std::string_view displayName) const;
  [[nodiscard]] std::vector<std::string> adapterIds() const;

 private:
  struct Entry {
    const IRadioAdapterDescriptor* descriptor{};
    std::vector<std::pair<std::string, SessionFactory>> paths;
  };
  std::unordered_map<std::string, Entry> entries_;
};

}  // namespace shdigi
