// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/RadioAdapterRegistry.hpp"

#include <stdexcept>
#include <utility>

namespace shdigi {

bool RadioAdapterRegistry::registerAdapter(
    const IRadioAdapterDescriptor& descriptor, SessionFactory factory, std::string pathId) {
  if (descriptor.id().empty() || pathId.empty() || !factory) return false;
  return entries_.emplace(std::string(descriptor.id()),
                          Entry{&descriptor, std::move(factory), std::move(pathId)}).second;
}

const IRadioAdapterDescriptor& RadioAdapterRegistry::descriptor(
    const std::string_view id) const {
  const auto found = entries_.find(std::string(id));
  if (found == entries_.end())
    throw std::out_of_range("Unknown radio adapter");
  return *found->second.descriptor;
}

std::unique_ptr<RadioEventSource> RadioAdapterRegistry::createSession(
    const std::string_view id, const std::string_view pathId) const {
  const auto found = entries_.find(std::string(id));
  if (found == entries_.end() || (!pathId.empty() && found->second.pathId != pathId)) return {};
  return found->second.factory();
}

bool RadioAdapterRegistry::supportsPath(std::string_view id, std::string_view pathId) const {
  const auto found = entries_.find(std::string(id));
  return found != entries_.end() && found->second.pathId == pathId;
}

std::optional<std::string> RadioAdapterRegistry::idForDisplayName(
    const std::string_view displayName) const {
  for (const auto& [id, entry] : entries_)
    if (entry.descriptor->displayName() == displayName) return id;
  return std::nullopt;
}

std::vector<std::string> RadioAdapterRegistry::adapterIds() const {
  std::vector<std::string> result;
  result.reserve(entries_.size());
  for (const auto& [id, entry] : entries_) {
    static_cast<void>(entry);
    result.push_back(id);
  }
  return result;
}

}  // namespace shdigi
