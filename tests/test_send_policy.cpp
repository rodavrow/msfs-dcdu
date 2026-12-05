// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include "core/mailbox.hpp"
#include "core/send_policy.hpp"

using namespace dcdu;

namespace {

Frame565 blank() { return Frame565(static_cast<size_t>(kOutW) * kOutH, 0); }

struct FakeClock {
    int64_t now = 1000;
    Clock fn() {
        return [this] { return now; };
    }
};

}  // namespace

TEST_CASE("changed_tiles_counts_only_differences_above_tolerance") {
    const Frame565 a = blank();
    Frame565 b = blank();
    CHECK(changed_tiles(a, b, 24) == 0);
    b[0] = to_rgb565(8, 0, 0);  // delta 8 in red
    CHECK(changed_tiles(a, b, 24) == 0);
    b[0] = to_rgb565(64, 0, 0);
    CHECK(changed_tiles(a, b, 24) == 1);
    b[static_cast<size_t>(319) * kOutW + 479] = to_rgb565(0, 0, 255);  // last tile
    CHECK(changed_tiles(a, b, 24) == 2);
    b[1] = to_rgb565(0, 255, 0);  // same tile as pixel 0
    CHECK(changed_tiles(a, b, 24) == 2);
    CHECK(changed_tiles(a, b, 255) == 0);
}

TEST_CASE("first_frame_after_connect_is_sent") {
    FakeClock clk;
    SendPolicy p(clk.fn(), 250, 30, 24);
    p.on_connected();
    CHECK(p.should_send(blank()));
}

TEST_CASE("unchanged_frame_is_not_resent") {
    FakeClock clk;
    SendPolicy p(clk.fn(), 250, 30, 24);
    p.on_connected();
    p.mark_sent(blank());
    clk.now += 5000;
    CHECK_FALSE(p.should_send(blank()));
}

TEST_CASE("changed_frame_waits_for_min_interval") {
    FakeClock clk;
    SendPolicy p(clk.fn(), 250, 30, 24);
    p.mark_sent(blank());
    Frame565 changed = blank();
    changed[100] = 0xFFFF;
    clk.now += 249;
    CHECK_FALSE(p.should_send(changed));
    clk.now += 1;
    CHECK(p.should_send(changed));
}

TEST_CASE("reconnect_forces_resend_even_inside_min_interval") {
    FakeClock clk;
    SendPolicy p(clk.fn(), 250, 30, 24);
    p.mark_sent(blank());
    p.on_connected();
    CHECK(p.should_send(blank()));
}

TEST_CASE("unchanged_frame_is_refreshed_after_full_refresh_period") {
    FakeClock clk;
    SendPolicy p(clk.fn(), 250, 30, 24);
    p.mark_sent(blank());
    clk.now += 29999;
    CHECK_FALSE(p.should_send(blank()));
    clk.now += 1;
    CHECK(p.should_send(blank()));
}

TEST_CASE("heartbeat_due_after_two_seconds_without_tx") {
    FakeClock clk;
    SendPolicy p(clk.fn(), 250, 30, 24);
    p.mark_any_tx();
    clk.now += 1999;
    CHECK_FALSE(p.heartbeat_due());
    clk.now += 1;
    CHECK(p.heartbeat_due());
    p.mark_sent(blank());  // a frame also counts as traffic
    CHECK_FALSE(p.heartbeat_due());
}

TEST_CASE("mailbox_keeps_only_the_newest_value") {
    Mailbox<int> box;
    CHECK_FALSE(box.wait_for(std::chrono::milliseconds(0)));
    box.put(1);
    box.put(2);
    CHECK(box.wait_for(std::chrono::milliseconds(0)));
    CHECK(box.take() == 2);
    CHECK_FALSE(box.take().has_value());
}
