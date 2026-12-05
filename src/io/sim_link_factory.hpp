// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>

#include "core/send_policy.hpp"  // Clock
#include "core/sim_link.hpp"

namespace dcdu {

// SimConnect when the build found the MSFS 2024 SDK, otherwise a backend that is never
// connected (button presses are then only logged).
std::unique_ptr<SimLink> make_sim_link(Clock clock);

// "SimConnect" or "none (built without the MSFS SDK)".
const char* sim_backend_name();

}  // namespace dcdu
