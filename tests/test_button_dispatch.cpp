// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include "core/sim_link.hpp"
#include "fake_sim.hpp"

using namespace dcdu;

namespace {

Config mapped() {
    Config c;
    c.buttons[2] = ButtonMap{"S_DCDU1_LSK1R", 1.0, 0.0, true};
    c.buttons[5] = ButtonMap{"S_DCDU1_LSK1L", 2.0, 0.0, false};
    return c;
}

}  // namespace

TEST_CASE("press_writes_value_press") {
    test::FakeSim sim;
    CHECK(dispatch_button(sim, mapped(), {2, true}).written());
    REQUIRE(sim.writes().size() == 1);
    CHECK(sim.writes()[0] == std::pair<std::string, double>{"S_DCDU1_LSK1R", 1.0});
}

TEST_CASE("release_writes_value_release_when_enabled") {
    test::FakeSim sim;
    CHECK(dispatch_button(sim, mapped(), {2, false}).written());
    CHECK(sim.writes()[0] == std::pair<std::string, double>{"S_DCDU1_LSK1R", 0.0});
}

TEST_CASE("release_is_skipped_when_send_release_is_false") {
    test::FakeSim sim;
    CHECK(dispatch_button(sim, mapped(), {5, true}).written());
    CHECK(dispatch_button(sim, mapped(), {5, false}).outcome == DispatchOutcome::NoReleaseWrite);
    REQUIRE(sim.writes().size() == 1);
    CHECK(sim.writes()[0].second == 2.0);
}

TEST_CASE("unmapped_or_out_of_range_buttons_write_nothing") {
    test::FakeSim sim;
    CHECK(dispatch_button(sim, mapped(), {0, true}).outcome == DispatchOutcome::NotMapped);
    CHECK(dispatch_button(sim, mapped(), {200, true}).outcome == DispatchOutcome::NotMapped);
    CHECK(sim.writes().empty());
}

TEST_CASE("disconnected_sim_drops_the_write") {
    test::FakeSim sim;
    sim.up = false;
    const auto r = dispatch_button(sim, mapped(), {2, true});
    CHECK(r.outcome == DispatchOutcome::SimDisconnected);
    CHECK(r.lvar == "S_DCDU1_LSK1R");
    CHECK(sim.writes().empty());
}
