// SPDX-License-Identifier: GPL-3.0-or-later
// Regression tests for defects found in the first code review (2026-12-05).
#include <doctest.h>

#include <atomic>

#include "core/config.hpp"
#include "core/image.hpp"
#include "fake_esp.hpp"
#include "io/esp_link.hpp"

using namespace dcdu;

TEST_CASE("test_regression_review_crop_overflow_is_rejected") {
    // x + w overflowed int and passed the bounds check, then read far past the image.
    CHECK(validate_crop({2147483000, 0, 1000, 10}, 600, 400).has_value());
    CHECK(validate_crop({0, 2147483000, 10, 1000}, 600, 400).has_value());
}

TEST_CASE("test_regression_review_crop_values_out_of_int_range_are_config_errors") {
    const auto r = parse_config(
        "[glassout]\npanel = D\n[esp]\nhost = h\n[image]\ncrop = 4294967306, 0, 10, 10\n");
    CHECK(std::holds_alternative<std::vector<ConfigError>>(r));
}

TEST_CASE("test_regression_review_semicolon_inside_a_value_is_kept") {
    const auto r = parse_config(
        "[glassout]\npanel = D\napp_key = a;b#c   ; real comment\n[esp]\nhost = h\n");
    REQUIRE(std::holds_alternative<Config>(r));
    CHECK(std::get<Config>(r).app_key == "a;b#c");
}

TEST_CASE("test_regression_review_display_dropping_us_does_not_cause_reconnect_storm") {
    test::FakeEsp esp;
    std::atomic<int64_t> now{0};
    EspLink link("127.0.0.1", esp.port(), [&] { return now.load(); });
    REQUIRE(link.try_connect());
    REQUIRE(esp.wait_for_connections(1));
    esp.close_client();
    for (int i = 0; i < 50 && link.connected(); ++i) link.poll_buttons(100);
    REQUIRE_FALSE(link.connected());
    CHECK_FALSE(link.try_connect());  // same instant: must wait for the backoff
    now += 1000;
    CHECK(link.try_connect());
}
