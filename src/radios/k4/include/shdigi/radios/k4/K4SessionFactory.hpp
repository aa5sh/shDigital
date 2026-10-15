// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/radios/RadioEventSource.hpp"

#include <memory>

namespace shdigi::k4 {

[[nodiscard]] std::unique_ptr<RadioEventSource> createNetworkSession();

}  // namespace shdigi::k4
