// SPDX-License-Identifier: GPL-3.0-or-later
// Used when the build has no MSFS SDK: never connected, so presses are only logged.
#include "io/sim_link_factory.hpp"

namespace dcdu {
namespace {

class NullSimLink : public SimLink {
public:
    void poll() override {}
    bool connected() const override { return false; }
    bool set_lvar(const std::string&, double) override { return false; }
};

}  // namespace

std::unique_ptr<SimLink> make_sim_link(Clock) { return std::make_unique<NullSimLink>(); }

const char* sim_backend_name() { return "none (built without the MSFS SDK)"; }

}  // namespace dcdu
