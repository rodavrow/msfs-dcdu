// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include "core/glassout_protocol.hpp"
#include "core/panel_select.hpp"

using namespace dcdu;
using namespace dcdu::glassout;

namespace {

std::vector<uint8_t> make_frame_bytes(const std::string& id, uint32_t frame_no, uint16_t w,
                                      uint16_t h, uint64_t ts, std::vector<uint8_t> jpeg) {
    std::vector<uint8_t> out;
    out.push_back(static_cast<uint8_t>(id.size()));
    out.insert(out.end(), id.begin(), id.end());
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(frame_no >> (8 * i)));
    out.push_back(static_cast<uint8_t>(w));
    out.push_back(static_cast<uint8_t>(w >> 8));
    out.push_back(static_cast<uint8_t>(h));
    out.push_back(static_cast<uint8_t>(h >> 8));
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>(ts >> (8 * i)));
    out.insert(out.end(), jpeg.begin(), jpeg.end());
    return out;
}

template <class T>
T as(  // by value: callers pass a temporary
    const std::variant<Message, std::string>& r) {
    if (auto* err = std::get_if<std::string>(&r)) FAIL("parse error: " << *err);
    const auto& m = std::get<Message>(r);
    REQUIRE(std::holds_alternative<T>(m));
    return std::get<T>(m);
}

}  // namespace

TEST_CASE("parse_frame_reads_header_and_jpeg_at_offset_1_plus_n_plus_16") {
    const auto bytes = make_frame_bytes("PFD_Captain", 42, 1024, 768, 0x0102030405060708ull,
                                        {0xFF, 0xD8, 0xFF, 0xD9});
    const auto f = parse_frame(bytes);
    REQUIRE(f.has_value());
    CHECK(f->panel_id == "PFD_Captain");
    CHECK(f->frame_number == 42);
    CHECK(f->width == 1024);
    CHECK(f->height == 768);
    CHECK(f->engine_ts_ms == 0x0102030405060708ull);
    REQUIRE(f->jpeg.size() == 4);
    CHECK(f->jpeg.data() == bytes.data() + 1 + 11 + 16);
}

TEST_CASE("parse_frame_handles_empty_and_max_length_ids") {
    CHECK(parse_frame(make_frame_bytes("", 1, 2, 3, 4, {1})).has_value());
    const auto f = parse_frame(make_frame_bytes(std::string(255, 'x'), 1, 2, 3, 4, {1, 2}));
    REQUIRE(f.has_value());
    CHECK(f->panel_id.size() == 255);
    CHECK(f->jpeg.size() == 2);
}

TEST_CASE("parse_frame_rejects_truncated_or_empty_messages") {
    auto bytes = make_frame_bytes("DCDU", 1, 2, 3, 4, {});
    CHECK_FALSE(parse_frame(bytes).has_value());  // no JPEG bytes
    bytes = make_frame_bytes("DCDU", 1, 2, 3, 4, {1});
    bytes.resize(10);
    CHECK_FALSE(parse_frame(bytes).has_value());
    CHECK_FALSE(parse_frame({}).has_value());
}

TEST_CASE("welcome_from_older_engine_without_optional_fields") {
    const auto& w = as<Welcome>(parse_message(
        R"({"type":"welcome","clientId":"c1","state":{"isAdmin":true},"panels":[],"configs":[]})"));
    CHECK(w.client_id == "c1");
    REQUIRE(w.state.has_value());
    CHECK(w.state->is_admin);
    CHECK(w.panels.empty());
    CHECK(w.candidates.empty());
}

TEST_CASE("welcome_with_panels_and_candidates") {
    const auto& w = as<Welcome>(parse_message(R"({
        "type":"welcome","clientId":"c2",
        "state":{"isAdmin":false,"msfsDetected":true,"isInFlight":true,
                 "msfsConnection":"connected","encoder":"idle","aircraft":"Fenix A320",
                 "directX":{"version":"12","supported":true},
                 "markerInjection":{"status":"ok","injectedCount":3}},
        "panels":[{"id":"DCDU_1","name":"Fenix DCDU","width":512,"height":384,"gpuMatched":true}],
        "configs":[],
        "candidateInfo":[{"panelId":"DCDU_1","candidateCount":2,"pick":0}]})"));
    REQUIRE(w.state.has_value());
    CHECK_FALSE(w.state->is_admin);
    CHECK(w.state->msfs_connection == "connected");
    CHECK(w.state->aircraft == "Fenix A320");
    CHECK(w.state->marker_status == "ok");
    CHECK(w.state->directx_version == "12");
    CHECK(w.state->directx_supported == true);
    REQUIRE(w.panels.size() == 1);
    CHECK(w.panels[0].id == "DCDU_1");
    CHECK(w.panels[0].width == 512);
    CHECK(w.panels[0].gpu_matched);
    REQUIRE(w.candidates.size() == 1);
    CHECK(w.candidates[0].count == 2);
}

TEST_CASE("state_with_null_aircraft_and_html_addon_warning") {
    const auto& s = as<StateMsg>(parse_message(
        R"({"type":"state","state":{"aircraft":null,"directX":null,
            "addonWarnings":[{"id":"x","html":"Update <b>GlassOut</b> add-on &amp; restart"}]}})"));
    CHECK(s.state.aircraft.empty());
    CHECK_FALSE(s.state.directx_version.has_value());
    REQUIRE(s.state.addon_warnings.size() == 1);
    CHECK(s.state.addon_warnings[0] == "Update GlassOut add-on & restart");
}

TEST_CASE("panels_candidate_heartbeat_and_unknown_messages") {
    CHECK(as<PanelsMsg>(parse_message(R"({"type":"panels","panels":[{"id":"a","name":"A"}]})"))
              .panels.size() == 1);
    CHECK(as<CandidateMsg>(parse_message(
              R"({"type":"candidateInfo","rows":[{"panelId":"a","candidateCount":3,"pick":1}]})"))
              .rows[0]
              .pick == 1);
    as<HeartbeatMsg>(parse_message(R"({"type":"heartbeat"})"));
    CHECK(as<UnknownMsg>(parse_message(R"({"type":"devices","devices":[]})")).type == "devices");
}

TEST_CASE("invalid_json_or_missing_type_is_an_error") {
    CHECK(std::holds_alternative<std::string>(parse_message("{not json")));
    CHECK(std::holds_alternative<std::string>(parse_message(R"({"panels":[]})")));
    CHECK(std::holds_alternative<std::string>(parse_message(R"([1,2])")));
}

TEST_CASE("wrongly_typed_fields_do_not_throw") {
    const auto r = parse_message(R"({"type":"panels","panels":[{"id":5,"width":"wide"}]})");
    CHECK(std::holds_alternative<std::string>(r));
}

TEST_CASE("client_messages_match_documented_shapes") {
    CHECK(make_subscribe("DCDU", 10) ==
          R"({"debug":false,"panelId":"DCDU","targetFps":10,"type":"subscribe.panel"})");
    CHECK(make_unsubscribe("DCDU") == R"({"panelId":"DCDU","type":"unsubscribe.panel"})");
    CHECK(make_candidate_pick("DCDU", 2) ==
          R"({"panelId":"DCDU","pick":2,"type":"set.candidatePick"})");
}

TEST_CASE("select_panel_by_id_name_and_status") {
    const std::vector<Panel> panels{
        {"PFD_Captain", "Captain PFD", 800, 800, true},
        {"DCDU_1", "Fenix dcdu left", 512, 384, false},
        {"dcdu", "Other", 10, 10, true},
    };
    auto s = select_panel(panels, "dcdu");
    CHECK(s.status == SelectStatus::Selected);  // exact id beats the name match
    CHECK(s.panel == &panels[2]);
    s = select_panel(panels, "FENIX DCDU");
    CHECK(s.status == SelectStatus::NotMatchedYet);
    CHECK(s.panel == &panels[1]);
    s = select_panel(panels, "PFD_Captain");
    CHECK(s.status == SelectStatus::Selected);
    s = select_panel(panels, "MCDU");
    CHECK(s.status == SelectStatus::NotFound);
    CHECK(s.panel == nullptr);
}

// Shape taken from a real GlassOut welcome (trimmed): fragments live in each config's profiles.
TEST_CASE("welcome_lists_fragments_from_every_profile_and_the_active_profile") {
    const auto w = as<Welcome>(parse_message(R"({"type":"welcome","activeProfileId":"p2",
        "panels":[{"id":"dcdu","name":"DCDU","width":512,"height":680,"gpuMatched":true}],
        "configs":[{"clientId":"c","ownerName":"PC","profiles":[
          {"id":"p1","name":"FBW A320","fragments":[]},
          {"id":"p2","name":"Fenix_A320","fragments":[{"id":"frag-1","name":"CPT DCDU",
            "panelId":"dcdu","x":1,"y":0,"width":508,"height":343}],"templates":[]}]}]})"));
    CHECK(w.active_profile_id == "p2");
    REQUIRE(w.fragments.size() == 1);
    const Fragment& f = w.fragments[0];
    CHECK(f.name == "CPT DCDU");
    CHECK(f.panel_id == "dcdu");
    CHECK(f.profile_id == "p2");
    CHECK(f.x == 1);
    CHECK(f.y == 0);
    CHECK(f.width == 508);
    CHECK(f.height == 343);
    CHECK(w.panels.size() == 1);
}

TEST_CASE("welcome_skips_malformed_fragments_and_keeps_the_rest") {
    const auto w = as<Welcome>(parse_message(R"({"type":"welcome",
        "panels":[{"id":"dcdu","name":"DCDU","width":512,"height":680,"gpuMatched":true}],
        "configs":[{"profiles":[{"id":"p","fragments":[
          {"name":"Bad","panelId":"dcdu","x":"one","y":0,"width":10,"height":10},
          "not an object",
          {"name":"Good","panelId":"dcdu","x":0,"y":0,"width":10,"height":10}]}]},
          "not a config"]})"));
    REQUIRE(w.fragments.size() == 1);
    CHECK(w.fragments[0].name == "Good");
    CHECK(w.panels.size() == 1);
}

TEST_CASE("welcome_without_configs_has_no_fragments") {
    const auto w = as<Welcome>(parse_message(R"({"type":"welcome","panels":[]})"));
    CHECK(w.fragments.empty());
    CHECK(w.active_profile_id.empty());
}

TEST_CASE("find_fragment_matches_the_whole_name_ignoring_case_and_prefers_the_active_profile") {
    const std::vector<Fragment> fragments{
        {"f1", "CPT DCDU", "dcdu", "other", 0, 0, 10, 10},
        {"f2", "CPT DCDU", "dcdu", "active", 1, 0, 508, 343},
        {"f3", "FO DCDU", "dcdu", "active", 1, 343, 508, 337},
    };
    CHECK(find_fragment(fragments, "cpt dcdu", "active") == &fragments[1]);
    CHECK(find_fragment(fragments, "CPT DCDU", "missing") == &fragments[0]);
    CHECK(find_fragment(fragments, "DCDU", "active") == nullptr);  // no partial matches
    CHECK(find_fragment(fragments, "", "active") == nullptr);
    CHECK(find_fragment({}, "CPT DCDU", "active") == nullptr);
}
