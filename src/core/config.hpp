// SPDX-License-Identifier: GPL-3.0-or-later
// msfs-dcdu.ini: INI-style configuration. See msfs-dcdu.ini.example for every key.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace dcdu {

constexpr int kButtonCount = 8;  // header P2 on the JC3248W535C

enum class ConnectionType { Viewer, Process };
enum class Encoding { Raw, Jpeg };
enum class LogLevel { Quiet, Normal, Verbose };

struct Crop {
    int x, y, w, h;
};

struct ButtonMap {
    std::string lvar;  // without the "L:" prefix
    double value_press = 1.0;
    double value_release = 0.0;
    bool send_release = true;
};

struct Config {
    // [glassout]
    std::string glassout_host = "127.0.0.1";
    uint16_t glassout_port = 8787;
    std::string app_key = "demo";
    ConnectionType connection_type = ConnectionType::Viewer;
    std::string panel;  // exact panel id, or case-insensitive name match (required)
    int candidate_pick = 0;
    int target_fps = 10;
    // [esp]
    std::string esp_host;  // IP or host name (required)
    uint16_t esp_port = 4711;
    // [image]
    Encoding encoding = Encoding::Raw;
    int jpeg_quality = 85;
    std::optional<Crop> crop;
    int diff_tolerance = 24;
    int min_send_interval_ms = 250;
    int full_refresh_s = 30;
    int esp_idle_release_s = 30;
    // [log]
    LogLevel log_level = LogLevel::Normal;
    std::string log_file;
    // [button.N]
    std::array<std::optional<ButtonMap>, kButtonCount> buttons;
};

struct ConfigError {
    int line;  // 0 when the error is not tied to a line (e.g. a missing required key)
    std::string message;
};

std::variant<Config, std::vector<ConfigError>> parse_config(std::string_view text);

}  // namespace dcdu
