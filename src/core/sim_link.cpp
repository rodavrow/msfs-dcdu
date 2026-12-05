// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/sim_link.hpp"

namespace dcdu {

DispatchResult dispatch_button(SimLink& sim, const Config& cfg, ButtonEvent event) {
    if (event.id >= kButtonCount || !cfg.buttons[event.id]) return {DispatchOutcome::NotMapped, {}};
    const ButtonMap& map = *cfg.buttons[event.id];
    const double value = event.pressed ? map.value_press : map.value_release;
    if (!event.pressed && !map.send_release)
        return {DispatchOutcome::NoReleaseWrite, map.lvar, value};
    if (!sim.connected()) return {DispatchOutcome::SimDisconnected, map.lvar, value};
    const bool ok = sim.set_lvar(map.lvar, value);
    return {ok ? DispatchOutcome::Written : DispatchOutcome::WriteFailed, map.lvar, value};
}

}  // namespace dcdu