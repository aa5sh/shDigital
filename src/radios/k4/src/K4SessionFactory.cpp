// SPDX-License-Identifier: Apache-2.0
#include "shdigi/radios/k4/K4SessionFactory.hpp"

#include "shdigi/radios/k4/K4NetworkSession.hpp"

namespace shdigi::k4 {

std::unique_ptr<RadioEventSource> createNetworkSession() {
  return std::make_unique<NetworkSession>();
}

}  // namespace shdigi::k4
