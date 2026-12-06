// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/glassout_protocol.hpp"

#include <nlohmann/json.hpp>

namespace dcdu::glassout {
namespace {

using nlohmann::json;

constexpr size_t kFixedAfterId = 4 + 2 + 2 + 8;  // frameNumber, width, height, timestamp

uint64_t read_le(const uint8_t* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    return v;
}

// Optional field accessors: a missing or null field gives the fallback; a field of the
// wrong type throws json::type_error, which parse_message turns into an error.
std::string str_or(const json& j, const char* key, std::string fallback = {}) {
    const auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    return it->get<std::string>();
}

bool bool_or(const json& j, const char* key, bool fallback = false) {
    const auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    return it->get<bool>();
}

int int_or(const json& j, const char* key, int fallback = 0) {
    const auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    return it->get<int>();
}

EngineState parse_state(const json& j) {
    EngineState s;
    if (!j.is_object()) return s;
    s.is_admin = bool_or(j, "isAdmin");
    s.msfs_detected = bool_or(j, "msfsDetected");
    s.is_in_flight = bool_or(j, "isInFlight");
    s.msfs_connection = str_or(j, "msfsConnection");
    s.encoder = str_or(j, "encoder");
    s.aircraft = str_or(j, "aircraft");
    if (const auto it = j.find("markerInjection"); it != j.end() && it->is_object())
        s.marker_status = str_or(*it, "status");
    if (const auto it = j.find("directX"); it != j.end() && it->is_object()) {
        if (const auto v = it->find("version"); v != it->end() && !v->is_null())
            s.directx_version = v->is_string() ? v->get<std::string>() : v->dump();
        if (const auto v = it->find("supported"); v != it->end() && v->is_boolean())
            s.directx_supported = v->get<bool>();
    }
    if (const auto it = j.find("addonWarnings"); it != j.end() && it->is_array())
        for (const auto& w : *it) s.addon_warnings.push_back(strip_html(str_or(w, "html")));
    return s;
}

std::vector<Panel> parse_panels(const json& j) {
    std::vector<Panel> out;
    if (!j.is_array()) return out;
    for (const auto& p : j)
        out.push_back({str_or(p, "id"), str_or(p, "name"), int_or(p, "width"),
                       int_or(p, "height"), bool_or(p, "gpuMatched")});
    return out;
}

// configs: [{profiles: [{id, fragments: [{id, name, panelId, x, y, width, height}]}]}].
// Not in the published protocol, so every level is optional and a malformed fragment is
// skipped rather than failing the whole welcome.
std::vector<Fragment> parse_fragments(const json& configs) {
    std::vector<Fragment> out;
    if (!configs.is_array()) return out;
    for (const auto& config : configs) {
        if (!config.is_object()) continue;
        const auto profiles = config.find("profiles");
        if (profiles == config.end() || !profiles->is_array()) continue;
        for (const auto& profile : *profiles) {
            if (!profile.is_object()) continue;
            const auto fragments = profile.find("fragments");
            if (fragments == profile.end() || !fragments->is_array()) continue;
            for (const auto& f : *fragments) {
                if (!f.is_object()) continue;
                try {
                    out.push_back({str_or(f, "id"), str_or(f, "name"), str_or(f, "panelId"),
                                   str_or(profile, "id"), int_or(f, "x"), int_or(f, "y"),
                                   int_or(f, "width"), int_or(f, "height")});
                } catch (const json::exception&) {
                    // wrong field type: skip this fragment only
                }
            }
        }
    }
    return out;
}

// candidateInfo is documented as {rows:[...]}; accept a bare array as well.
std::vector<CandidateRow> parse_candidates(const json& j) {
    const json* rows = &j;
    if (j.is_object()) {
        const auto it = j.find("rows");
        if (it == j.end()) return {};
        rows = &*it;
    }
    std::vector<CandidateRow> out;
    if (!rows->is_array()) return out;
    for (const auto& r : *rows)
        out.push_back({str_or(r, "panelId"), int_or(r, "candidateCount"), int_or(r, "pick")});
    return out;
}

Message to_message(const json& j, const std::string& type) {
    if (type == "welcome") {
        Welcome w;
        w.client_id = str_or(j, "clientId");
        if (const auto it = j.find("state"); it != j.end() && it->is_object())
            w.state = parse_state(*it);
        if (const auto it = j.find("panels"); it != j.end()) w.panels = parse_panels(*it);
        if (const auto it = j.find("candidateInfo"); it != j.end())
            w.candidates = parse_candidates(*it);
        if (const auto it = j.find("configs"); it != j.end()) w.fragments = parse_fragments(*it);
        w.active_profile_id = str_or(j, "activeProfileId");
        return w;
    }
    if (type == "state") {
        // The engine sends the fields at the top level; also accept them nested under "state".
        const auto it = j.find("state");
        return StateMsg{parse_state(it != j.end() && it->is_object() ? *it : j)};
    }
    if (type == "panels") {
        const auto it = j.find("panels");
        return PanelsMsg{it != j.end() ? parse_panels(*it) : std::vector<Panel>{}};
    }
    if (type == "candidateInfo") return CandidateMsg{parse_candidates(j)};
    if (type == "heartbeat") return HeartbeatMsg{};
    return UnknownMsg{type};
}

}  // namespace

std::optional<Frame> parse_frame(std::span<const uint8_t> m) {
    if (m.empty()) return std::nullopt;
    const size_t id_len = m[0];
    const size_t jpeg_offset = 1 + id_len + kFixedAfterId;
    if (m.size() <= jpeg_offset) return std::nullopt;  // also rejects an empty JPEG
    const uint8_t* p = m.data() + 1 + id_len;
    Frame f;
    f.panel_id.assign(reinterpret_cast<const char*>(m.data() + 1), id_len);
    f.frame_number = static_cast<uint32_t>(read_le(p, 4));
    f.width = static_cast<uint16_t>(read_le(p + 4, 2));
    f.height = static_cast<uint16_t>(read_le(p + 6, 2));
    f.engine_ts_ms = read_le(p + 8, 8);
    f.jpeg = m.subspan(jpeg_offset);
    return f;
}

std::variant<Message, std::string> parse_message(std::string_view text) {
    const json j = json::parse(text, nullptr, /*allow_exceptions=*/false);
    if (j.is_discarded()) return std::string("invalid JSON");
    if (!j.is_object()) return std::string("message is not a JSON object");
    const auto type_it = j.find("type");
    if (type_it == j.end() || !type_it->is_string())
        return std::string("message has no \"type\" string");
    try {
        return to_message(j, type_it->get<std::string>());
    } catch (const json::exception& e) {
        return std::string("unexpected field type in \"") + type_it->get<std::string>() +
               "\": " + e.what();
    }
}

std::string make_subscribe(std::string_view panel_id, int target_fps) {
    return json{{"type", "subscribe.panel"},
                {"panelId", panel_id},
                {"targetFps", target_fps},
                {"debug", false}}
        .dump();
}

std::string make_unsubscribe(std::string_view panel_id) {
    return json{{"type", "unsubscribe.panel"}, {"panelId", panel_id}}.dump();
}

std::string make_candidate_pick(std::string_view panel_id, int pick) {
    return json{{"type", "set.candidatePick"}, {"panelId", panel_id}, {"pick", pick}}.dump();
}

std::string strip_html(std::string_view html) {
    std::string out;
    bool in_tag = false;
    for (size_t i = 0; i < html.size(); ++i) {
        const char c = html[i];
        if (in_tag) {
            in_tag = c != '>';
            continue;
        }
        if (c == '<') {
            in_tag = true;
            continue;
        }
        if (c == '&') {
            static constexpr std::pair<std::string_view, char> kEntities[] = {
                {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&#39;", '\''},
                {"&nbsp;", ' '}};
            bool matched = false;
            for (const auto& [name, ch] : kEntities) {
                if (html.substr(i, name.size()) == name) {
                    out.push_back(ch);
                    i += name.size() - 1;
                    matched = true;
                    break;
                }
            }
            if (matched) continue;
        }
        out.push_back(c);
    }
    return out;
}

}  // namespace dcdu::glassout
