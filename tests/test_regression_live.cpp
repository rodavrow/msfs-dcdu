// SPDX-License-Identifier: GPL-3.0-or-later
// Regressions found running against the real GlassOut engine and display (2026-12-06).
#include <doctest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/glassout_protocol.hpp"
#include "io/log.hpp"

using namespace dcdu;
using namespace dcdu::glassout;

// The GlassOut panel list (22 panels with the Fenix) was cut off at 1024 characters,
// hiding panels the user needed to pick from.
TEST_CASE("test_regression_live_long_log_message_is_written_in_full") {
    const auto path = std::filesystem::temp_directory_path() / "msfs-dcdu-log-test.txt";
    std::filesystem::remove(path);
    REQUIRE(log::init(LogLevel::Quiet, path.string()));

    const std::string body(5000, 'x');
    log::warn("start %s end", body.c_str());
    REQUIRE(log::init(LogLevel::Normal, ""));  // closes the file

    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    in.close();
    std::filesystem::remove(path);
    CHECK(text.str().find("start " + body + " end") != std::string::npos);
}

// Regression: the real engine sends "state" with its fields at the top level, not under a
// nested "state" key. Every update read as "not admin, state unknown", so the bridge
// warned that GlassOut was not running as administrator when it was.
TEST_CASE("test_regression_live_flat_state_message_is_parsed") {
    // Trimmed from a real GlassOut 8787 message.
    const auto parsed = parse_message(
        R"({"type":"state","isAdmin":true,"msfsDetected":true,"isInFlight":true,)"
        R"("aircraft":"FenixA320 CFM SL","encoder":"active","msfsConnection":"connected",)"
        R"("directX":{"version":12,"supported":true},"markerInjection":{"status":"ok"},)"
        R"("hookDiagnosis":null,"userMismatch":null})");
    const auto* msg = std::get_if<Message>(&parsed);
    REQUIRE(msg != nullptr);
    const auto* state = std::get_if<StateMsg>(msg);
    REQUIRE(state != nullptr);
    CHECK(state->state.is_admin);
    CHECK(state->state.is_in_flight);
    CHECK(state->state.aircraft == "FenixA320 CFM SL");
    CHECK(state->state.marker_status == "ok");
}
