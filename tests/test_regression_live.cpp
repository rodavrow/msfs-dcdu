// SPDX-License-Identifier: GPL-3.0-or-later
// Regressions found running against the real GlassOut engine and display (2026-12-06).
#include <doctest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "io/log.hpp"

using namespace dcdu;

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

