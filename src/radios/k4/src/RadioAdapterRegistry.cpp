// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/RadioAdapterRegistry.hpp"

#include <stdexcept>
#include <utility>

namespace shdigi {

bool RadioAdapterRegistry::registerAdapter(
    const IRadioAdapterDescriptor& descriptor, SessionFactory factory, std::string pathId) {
  if (descriptor.id().empty() || pathId.empty() || !factory) return false;
  auto& entry = entries_[std::string(descriptor.id())];
  if (entry.descriptor && entry.descriptor != &descriptor) return false;
  for (const auto& [path, existing] : entry.paths) {
    static_cast<void>(existing);
    if (path == pathId) return false;
  }
  entry.descriptor = &descriptor;
  entry.paths.emplace_back(std::move(pathId), std::move(factory));
  return true;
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
  if (found == entries_.end() || found->second.paths.empty()) return {};
  if (pathId.empty()) return found->second.paths.front().second();
  for (const auto& [path, factory] : found->second.paths)
    if (path == pathId) return factory();
  return {};
}

bool RadioAdapterRegistry::supportsPath(std::string_view id, std::string_view pathId) const {
  const auto found = entries_.find(std::string(id));
  if (found == entries_.end()) return false;
  for (const auto& [path, factory] : found->second.paths) {
    static_cast<void>(factory);
    if (path == pathId) return true;
  }
  return false;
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
