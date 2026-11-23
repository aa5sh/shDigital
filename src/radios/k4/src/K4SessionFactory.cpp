// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4SessionFactory.hpp"

#include "shdigi/radios/k4/K4NetworkSession.hpp"

namespace shdigi::k4 {

std::unique_ptr<RadioEventSource> createNetworkSession() {
  return std::make_unique<NetworkSession>();
}

}  // namespace shdigi::k4
