// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace dcdu {

// Initialises Winsock 2.2 once per process (thread-safe). Throws std::runtime_error if
// Winsock is unavailable.
void ensure_winsock();

}  // namespace dcdu
