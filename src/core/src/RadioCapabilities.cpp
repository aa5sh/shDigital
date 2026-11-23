// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/RadioCapabilities.hpp"

#include <algorithm>

namespace shdigi {

bool RadioCapabilities::hasReceiver(const ReceiverId& id) const {
  return std::ranges::any_of(receivers,
                             [&id](const auto& receiver) {
                               return receiver.id == id;
                             });
}

}  // namespace shdigi
