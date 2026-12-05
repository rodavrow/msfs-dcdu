// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include <fstream>
#include <sstream>

#include "core/config.hpp"

using namespace dcdu;

namespace {

const char* kMinimal = "[glassout]\npanel = DCDU\n[esp]\nhost = 192.168.20.78\n";

Config ok(std::string_view text) {
    auto r = parse_config(text);
    if (auto* errs = std::get_if<std::vector<ConfigError>>(&r)) {
        for (const auto& e : *errs) MESSAGE("line " << e.line << ": " << e.message);
        FAIL("expected config to parse");
    }
    return std::get<Config>(r);
}

std::vector<ConfigError> errors(std::string_view text) {
    auto r = parse_config(text);
    REQUIRE(std::holds_alternative<std::vector<ConfigError>>(r));
    return std::get<std::vector<ConfigError>>(r);
}

bool any_error_mentions(const std::vector<ConfigError>& errs, std::string_view needle, int line) {
    for (const auto& e : errs)
        if (e.message.find(needle) != std::string::npos && (line < 0 || e.line == line))
            return true;
    return false;
}

}  // namespace

TEST_CASE("minimal_config_gets_spec_defaults") {
    const Config c = ok(kMinimal);
    CHECK(c.glassout_host == "127.0.0.1");
    CHECK(c.glassout_port == 8787);
    CHECK(c.app_key == "demo");
    CHECK(c.connection_type == ConnectionType::Viewer);
    CHECK(c.panel == "DCDU");
    CHECK(c.candidate_pick == 0);
    CHECK(c.target_fps == 10);
    CHECK(c.esp_host == "192.168.20.78");
    CHECK(c.esp_port == 4711);
    CHECK(c.encoding == Encoding::Raw);
    CHECK(c.jpeg_quality == 85);
    CHECK_FALSE(c.crop.has_value());
    CHECK(c.diff_tolerance == 24);
    CHECK(c.min_send_interval_ms == 250);
    CHECK(c.full_refresh_s == 30);
    CHECK(c.esp_idle_release_s == 30);
    CHECK(c.log_level == LogLevel::Normal);
    for (const auto& b : c.buttons) CHECK_FALSE(b.has_value());
}

TEST_CASE("example_file_parses_with_fenix_button_mapping") {
    std::ifstream f(MSFS_DCDU_SOURCE_DIR "/msfs-dcdu.ini.example");
    REQUIRE(f.good());
    std::stringstream ss;
    ss << f.rdbuf();
    const Config c = ok(ss.str());
    REQUIRE(c.buttons[2].has_value());
    CHECK(c.buttons[2]->lvar == "S_DCDU1_LSK1R");
    CHECK(c.buttons[2]->value_press == 1.0);
    CHECK(c.buttons[2]->value_release == 0.0);
    CHECK(c.buttons[2]->send_release);
    for (const auto& b : c.buttons) CHECK(b.has_value());
}

TEST_CASE("comments_and_case_are_handled") {
    const Config c = ok(
        "# full-line hash comment\n"
        "; full-line semicolon comment\n"
        "[GlassOut]\n"
        "Panel = Fenix DCDU   ; inline comment\n"
        "CONNECTION_TYPE = Process\n"
        "[esp]\n"
        "host = dcdu.local\n"
        "[image]\n"
        "encoding = JPEG\n"
        "crop = 10, 20, 300, 200\n");
    CHECK(c.panel == "Fenix DCDU");
    CHECK(c.connection_type == ConnectionType::Process);
    CHECK(c.encoding == Encoding::Jpeg);
    REQUIRE(c.crop.has_value());
    CHECK(c.crop->x == 10);
    CHECK(c.crop->h == 200);
}

TEST_CASE("empty_crop_means_no_crop") {
    const Config c = ok(std::string(kMinimal) + "[image]\ncrop =\n");
    CHECK_FALSE(c.crop.has_value());
}

TEST_CASE("lvar_prefix_is_optional") {
    const Config c = ok(std::string(kMinimal) + "[button.0]\nlvar = L:S_DCDU1_PGUP\n");
    REQUIRE(c.buttons[0].has_value());
    CHECK(c.buttons[0]->lvar == "S_DCDU1_PGUP");
}

TEST_CASE("missing_required_keys_are_reported_by_name") {
    const auto errs = errors("[glassout]\nhost = 127.0.0.1\n");
    CHECK(any_error_mentions(errs, "glassout.panel", 0));
    CHECK(any_error_mentions(errs, "esp.host", 0));
}

TEST_CASE("out_of_range_values_are_errors_with_line_numbers") {
    const auto errs = errors(
        "[glassout]\n"          // 1
        "panel = DCDU\n"        // 2
        "target_fps = 5\n"      // 3
        "connection_type = x\n" // 4
        "[esp]\n"               // 5
        "host = h\n"            // 6
        "port = 70000\n"        // 7
        "[image]\n"             // 8
        "jpeg_quality = 0\n"    // 9
        "crop = 1,2,3\n"        // 10
        "[button.8]\n"          // 11
        "lvar = X\n");          // 12
    CHECK(any_error_mentions(errs, "target_fps", 3));
    CHECK(any_error_mentions(errs, "connection_type", 4));
    CHECK(any_error_mentions(errs, "port", 7));
    CHECK(any_error_mentions(errs, "jpeg_quality", 9));
    CHECK(any_error_mentions(errs, "crop", 10));
    CHECK(any_error_mentions(errs, "button.8", 11));
}

TEST_CASE("crop_with_non_positive_size_is_an_error") {
    const auto errs = errors(std::string(kMinimal) + "[image]\ncrop = 0,0,0,10\n");
    CHECK(any_error_mentions(errs, "crop", 6));
}

TEST_CASE("button_without_lvar_is_an_error") {
    const auto errs = errors(std::string(kMinimal) + "[button.1]\nvalue_press = 2\n");
    CHECK(any_error_mentions(errs, "button.1", -1));
}

TEST_CASE("malformed_lines_are_errors") {
    const auto errs = errors(std::string(kMinimal) + "this is not a key value\n[unclosed\n");
    CHECK(any_error_mentions(errs, "expected", 5));
    CHECK(any_error_mentions(errs, "section", 6));
}

TEST_CASE("unknown_keys_and_sections_are_ignored") {
    const Config c = ok(std::string(kMinimal) + "future_key = 1\n[future]\nx = y\n");
    CHECK(c.panel == "DCDU");
}
