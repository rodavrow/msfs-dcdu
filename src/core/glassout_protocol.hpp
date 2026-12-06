// SPDX-License-Identifier: GPL-3.0-or-later
// GlassOut engine WebSocket protocol (https://glassout.flyingart.dev/library/developers/).
// Only the subset the bridge needs. Fields that only newer engines send are optional.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace dcdu::glassout {

// Binary WS message: u8 idLen | panelId | u32 frameNumber | u16 width | u16 height |
// u64 engineTimestampMs | JPEG (to end). Little-endian.
struct Frame {
    std::string panel_id;
    uint32_t frame_number;
    uint16_t width;
    uint16_t height;
    uint64_t engine_ts_ms;
    std::span<const uint8_t> jpeg;  // points into the buffer given to parse_frame
};
std::optional<Frame> parse_frame(std::span<const uint8_t> message);

struct Panel {
    std::string id;
    std::string name;
    int width = 0;
    int height = 0;
    bool gpu_matched = false;
};

struct EngineState {
    bool is_admin = false;
    bool msfs_detected = false;
    bool is_in_flight = false;
    std::string msfs_connection;  // connected | connecting | waiting-for-flight | error | off
    std::string encoder;          // active | idle | error
    std::string aircraft;         // empty when none
    std::string marker_status;    // no-msfs | pending | ok | failed
    std::optional<std::string> directx_version;
    std::optional<bool> directx_supported;
    std::vector<std::string> addon_warnings;  // plain text (HTML stripped)
};

struct CandidateRow {
    std::string panel_id;
    int count = 0;
    int pick = 0;
};

// A rectangle of a panel the user saved in GlassOut under a name (welcome "configs").
struct Fragment {
    std::string id;
    std::string name;
    std::string panel_id;
    std::string profile_id;  // the GlassOut profile it belongs to
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct Welcome {
    std::string client_id;
    std::optional<EngineState> state;
    std::vector<Panel> panels;
    std::vector<CandidateRow> candidates;
    std::vector<Fragment> fragments;  // from every profile; malformed entries are skipped
    std::string active_profile_id;
};
struct StateMsg { EngineState state; };
struct PanelsMsg { std::vector<Panel> panels; };
struct CandidateMsg { std::vector<CandidateRow> rows; };
struct HeartbeatMsg {};
struct UnknownMsg { std::string type; };

using Message =
    std::variant<Welcome, StateMsg, PanelsMsg, CandidateMsg, HeartbeatMsg, UnknownMsg>;

// Returns the message, or an error description for invalid JSON / missing "type".
std::variant<Message, std::string> parse_message(std::string_view json);

std::string make_subscribe(std::string_view panel_id, int target_fps);
std::string make_unsubscribe(std::string_view panel_id);
std::string make_candidate_pick(std::string_view panel_id, int pick);

// addonWarnings carry limited HTML; the bridge only ever logs plain text.
std::string strip_html(std::string_view html);

}  // namespace dcdu::glassout
