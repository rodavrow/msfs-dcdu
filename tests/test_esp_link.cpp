// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include <atomic>
#include <chrono>

#include "core/image.hpp"
#include "fake_esp.hpp"
#include "io/esp_link.hpp"

using namespace dcdu;
using namespace std::chrono_literals;

namespace {

struct FakeClock {
    std::atomic<int64_t> now{0};
    Clock fn() {
        return [this] { return now.load(); };
    }
};

// Repeats |step| (which blocks in poll_buttons for up to 100 ms) until it returns true,
// for at most 5 s.
template <class Step>
bool eventually(Step step) {
    for (int i = 0; i < 50; ++i)
        if (step()) return true;
    return false;
}

}  // namespace

TEST_CASE("raw_frame_and_heartbeat_reach_the_display") {
    test::FakeEsp esp;
    FakeClock clk;
    EspLink link("127.0.0.1", esp.port(), clk.fn());
    REQUIRE(link.try_connect());
    const auto bytes = frame565_bytes(Frame565(static_cast<size_t>(kOutW) * kOutH, 0x1234));
    REQUIRE(link.send_image(wire::Type::Raw565, kOutW, kOutH, bytes));
    REQUIRE(link.send_heartbeat());
    REQUIRE(link.send_image(wire::Type::Raw565, kOutW, kOutH, bytes));
    REQUIRE(esp.wait_for(wire::Type::Raw565, 2));
    REQUIRE(esp.wait_for(wire::Type::Heartbeat, 1));
    const auto frames = esp.received(wire::Type::Raw565);
    CHECK(frames[0].payload.size() == 307200);
    CHECK(frames[0].payload[0] == 0x34);
    CHECK(frames[0].payload[1] == 0x12);
    CHECK(frames[1].seq > frames[0].seq);
}

TEST_CASE("button_events_from_the_display_are_returned") {
    test::FakeEsp esp;
    FakeClock clk;
    EspLink link("127.0.0.1", esp.port(), clk.fn());
    REQUIRE(link.try_connect());
    REQUIRE(esp.wait_for_connections(1));
    esp.send_button(3, true);
    esp.send_button(3, false);
    std::vector<ButtonEvent> events;
    REQUIRE(eventually([&] {
        for (const auto& e : link.poll_buttons(100)) events.push_back(e);
        return events.size() >= 2;
    }));
    CHECK(events[0].id == 3);
    CHECK(events[0].pressed);
    CHECK_FALSE(events[1].pressed);
}

TEST_CASE("bad_magic_from_the_display_closes_the_link") {
    test::FakeEsp esp;
    FakeClock clk;
    EspLink link("127.0.0.1", esp.port(), clk.fn());
    REQUIRE(link.try_connect());
    REQUIRE(esp.wait_for_connections(1));
    esp.send_raw(std::vector<uint8_t>(18, 0xAB));
    REQUIRE(eventually([&] {
        link.poll_buttons(100);
        return !link.connected();
    }));
}

TEST_CASE("display_closing_the_connection_is_detected") {
    test::FakeEsp esp;
    FakeClock clk;
    EspLink link("127.0.0.1", esp.port(), clk.fn());
    REQUIRE(link.try_connect());
    REQUIRE(esp.wait_for_connections(1));
    esp.close_client();
    REQUIRE(eventually([&] {
        link.poll_buttons(100);
        return !link.connected();
    }));
}

TEST_CASE("dial_failure_backs_off_before_retrying") {
    uint16_t closed_port = 0;
    {
        test::FakeEsp gone;  // grab a free port, then close it
        closed_port = gone.port();
    }
    FakeClock clk;
    EspLink link("127.0.0.1", closed_port, clk.fn());
    CHECK_FALSE(link.try_connect());
    clk.now = 999;
    CHECK_FALSE(link.try_connect());  // inside the 1 s backoff: no dial
    test::FakeEsp esp;
    EspLink link2("127.0.0.1", esp.port(), clk.fn());
    CHECK(link2.try_connect());
}

TEST_CASE("unresolvable_host_fails_without_throwing") {
    FakeClock clk;
    EspLink link("no-such-host.invalid", 4711, clk.fn());
    CHECK_FALSE(link.try_connect());
    CHECK_FALSE(link.connected());
}

TEST_CASE("sending_while_disconnected_fails_cleanly") {
    FakeClock clk;
    EspLink link("127.0.0.1", 1, clk.fn());
    CHECK_FALSE(link.send_heartbeat());
    CHECK(link.poll_buttons().empty());
}
