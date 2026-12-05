// SPDX-License-Identifier: GPL-3.0-or-later
// Writes to the simulator. The real implementation is SimConnect (io/); tests use a fake.
#pragma once

#include <cstdint>
#include <string>

#include "core/config.hpp"

namespace dcdu {

struct ButtonEvent {
    uint8_t id;
    bool pressed;
};

class SimLink {
public:
    virtual ~SimLink() = default;
    // Connects/reconnects as needed and processes pending simulator messages.
    // Called regularly from one thread; must not block for long.
    virtual void poll() = 0;
    virtual bool connected() const = 0;
    // Writes L:<name> = value on the user aircraft. False if not connected or rejected.
    virtual bool set_lvar(const std::string& name, double value) = 0;
};

enum class DispatchOutcome { Written, WriteFailed, NotMapped, NoReleaseWrite, SimDisconnected };

struct DispatchResult {
    DispatchOutcome outcome;
    std::string lvar;  // empty when NotMapped
    double value = 0;
    bool written() const { return outcome == DispatchOutcome::Written; }
};

// Applies the [button.N] mapping: press writes value_press; release writes value_release
// when send_release is set. Writes while disconnected are dropped (not queued).
DispatchResult dispatch_button(SimLink& sim, const Config& cfg, ButtonEvent event);

}  // namespace dcdu
