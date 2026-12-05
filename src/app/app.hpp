// SPDX-License-Identifier: GPL-3.0-or-later
// Wires GlassOut -> image pipeline -> display, and display buttons -> simulator.
#pragma once

#include <atomic>
#include <memory>

#include "core/config.hpp"
#include "core/send_policy.hpp"
#include "core/sim_link.hpp"

namespace dcdu {

class App {
public:
    App(Config cfg, std::unique_ptr<SimLink> sim, Clock clock);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Runs until |stop| becomes true. Returns the process exit code.
    int run(const std::atomic<bool>& stop);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace dcdu
