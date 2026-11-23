// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/RadioEventSource.hpp"

#include <memory>

namespace shdigi::k4 {

[[nodiscard]] std::unique_ptr<RadioEventSource> createNetworkSession();

}  // namespace shdigi::k4
