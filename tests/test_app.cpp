// SPDX-License-Identifier: GPL-3.0-or-later
// End to end: fake GlassOut engine -> App -> fake display, and display buttons -> fake sim.
#include <doctest.h>

#include <chrono>
#include <optional>
#include <string>
#include <thread>

#include "app/app.hpp"
#include "core/glassout_protocol.hpp"
#include "core/jpeg_codec.hpp"
#include "fake_esp.hpp"
#include "fake_glassout.hpp"
#include "fake_sim.hpp"

using namespace dcdu;
using namespace std::chrono_literals;

namespace {

int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string welcome(bool gpu_matched) {
    return std::string(R"({"type":"welcome","clientId":"c","state":{"isAdmin":true},"configs":[],)") +
           R"("panels":[{"id":"PFD","name":"PFD","width":800,"height":800,"gpuMatched":true},)" +
           R"({"id":"DCDU_1","name":"Fenix DCDU","width":400,"height":300,"gpuMatched":)" +
           (gpu_matched ? "true" : "false") + "}]}";
}

std::vector<uint8_t> panel_frame(const std::string& id, uint8_t green) {
    Rgb888 img{400, 300, std::vector<uint8_t>(400 * 300 * 3, 0)};
    for (size_t i = 1; i < img.px.size(); i += 3) img.px[i] = green;
    const auto jpeg = jpeg::encode(img, 90);
    std::vector<uint8_t> b{static_cast<uint8_t>(id.size())};
    b.insert(b.end(), id.begin(), id.end());
    b.resize(b.size() + 16, 0);
    b.insert(b.end(), jpeg.begin(), jpeg.end());
    return b;
}

// 400x300 panel: top half green, bottom half red.
std::vector<uint8_t> two_tone_frame(const std::string& id) {
    Rgb888 img{400, 300, std::vector<uint8_t>(400 * 300 * 3, 0)};
    for (size_t px = 0; px < 400 * 300; ++px) img.px[px * 3 + (px < 400 * 150 ? 1 : 0)] = 255;
    const auto jpeg = jpeg::encode(img, 95);
    std::vector<uint8_t> b{static_cast<uint8_t>(id.size())};
    b.insert(b.end(), id.begin(), id.end());
    b.resize(b.size() + 16, 0);
    b.insert(b.end(), jpeg.begin(), jpeg.end());
    return b;
}

size_t count_texts(test::FakeGlassOut& g, const std::string& needle) {
    size_t n = 0;
    for (const auto& t : g.texts()) n += t.find(needle) != std::string::npos ? 1 : 0;
    return n;
}

struct HarnessOptions {
    bool gpu_matched = true;
    int idle_release_s = 30;
    std::string panel = "fenix dcdu";
    std::string welcome;  // empty = welcome(gpu_matched)
    std::optional<Crop> crop;
};

// Runs an App on its own thread for the duration of a test.
struct Harness {
    test::FakeGlassOut glassout;
    test::FakeEsp esp;
    test::FakeSim* sim = nullptr;
    std::atomic<bool> stop{false};
    std::unique_ptr<App> app;
    std::thread thread;

    explicit Harness(HarnessOptions o = {}) {
        const std::string hello = o.welcome.empty() ? welcome(o.gpu_matched) : o.welcome;
        glassout.on_client = [hello](test::FakeGlassOut& g) { g.send_text(hello); };
        Config c;
        c.glassout_port = glassout.port();
        c.panel = o.panel;
        c.crop = o.crop;
        c.esp_host = "127.0.0.1";
        c.esp_port = esp.port();
        c.esp_idle_release_s = o.idle_release_s;
        c.buttons[2] = ButtonMap{"S_DCDU1_LSK1R", 1, 0, true};
        auto fake = std::make_unique<test::FakeSim>();
        sim = fake.get();
        app = std::make_unique<App>(c, std::move(fake), steady_ms);
        thread = std::thread([this] { app->run(stop); });
    }
    ~Harness() {
        stop = true;
        thread.join();
    }
};

}  // namespace

TEST_CASE("app_streams_the_configured_panel_to_the_display_as_raw_480x320") {
    Harness h;
    REQUIRE(h.glassout.wait_for_text(R"("panelId":"DCDU_1")"));
    CHECK(count_texts(h.glassout, "subscribe.panel") == 1);
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 200)));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 1));
    const auto f = h.esp.received(wire::Type::Raw565)[0];
    CHECK(f.width == 480);
    CHECK(f.height == 320);
    CHECK(f.payload.size() == 307200);
}

TEST_CASE("app_ignores_frames_for_other_panels") {
    Harness h;
    REQUIRE(h.glassout.wait_for_text("subscribe.panel"));
    REQUIRE(h.glassout.send_binary(panel_frame("PFD", 200)));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 10)));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 1));
    const auto f = h.esp.received(wire::Type::Raw565)[0];
    // Pixel in the middle is dark green (10), not the PFD's bright green (200).
    const size_t mid = (160 * 480 + 240) * 2;
    const uint16_t px = static_cast<uint16_t>(f.payload[mid] | (f.payload[mid + 1] << 8));
    CHECK(((px >> 5) & 0x3F) < 10);
}

TEST_CASE("app_does_not_resend_unchanged_frames_but_sends_changes") {
    Harness h;
    REQUIRE(h.glassout.wait_for_text("subscribe.panel"));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 100)));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 1));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 100)));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 100)));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 250)));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 2));
    CHECK_FALSE(h.esp.wait_for(wire::Type::Raw565, 3, 600ms));
}

TEST_CASE("reconnects_and_resubscribes") {
    Harness h;
    REQUIRE(h.glassout.wait_for_text("subscribe.panel"));
    const size_t before = h.glassout.texts().size();
    h.glassout.drop_client();
    REQUIRE(h.glassout.wait_for_clients(2));
    REQUIRE(h.glassout.wait_for_text("subscribe.panel", before));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 120)));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 1));
}

TEST_CASE("panel_is_subscribed_only_once_gpu_matched") {
    Harness h({.gpu_matched = false});
    REQUIRE(h.glassout.wait_for_clients(1));
    CHECK_FALSE(h.glassout.wait_for_text("subscribe.panel", 0, 300ms));
    h.glassout.send_text(
        R"({"type":"panels","panels":[{"id":"DCDU_1","name":"Fenix DCDU","width":400,"height":300,"gpuMatched":true}]})");
    REQUIRE(h.glassout.wait_for_text("subscribe.panel"));
}

TEST_CASE("test_regression_review_panel_that_disappears_and_returns_is_resubscribed") {
    Harness h;
    REQUIRE(h.glassout.wait_for_text("subscribe.panel"));
    h.glassout.send_text(R"({"type":"panels","panels":[]})");
    const size_t before = h.glassout.texts().size();
    h.glassout.send_text(
        R"({"type":"panels","panels":[{"id":"DCDU_1","name":"Fenix DCDU","width":400,"height":300,"gpuMatched":true}]})");
    CHECK(h.glassout.wait_for_text("subscribe.panel", before));
}

TEST_CASE("display_is_released_when_frames_stop") {
    Harness h({.idle_release_s = 1});
    REQUIRE(h.glassout.wait_for_text("subscribe.panel"));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 120)));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 1));
    CHECK(h.esp.wait_for_disconnect(5s));
}

TEST_CASE("display_buttons_write_lvars") {
    Harness h;
    REQUIRE(h.glassout.wait_for_text("subscribe.panel"));
    REQUIRE(h.glassout.send_binary(panel_frame("DCDU_1", 120)));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 1));
    h.esp.send_button(2, true);
    h.esp.send_button(2, false);
    REQUIRE(h.sim->wait_for_writes(2));
    const auto w = h.sim->writes();
    CHECK(w[0] == std::pair<std::string, double>{"S_DCDU1_LSK1R", 1.0});
    CHECK(w[1] == std::pair<std::string, double>{"S_DCDU1_LSK1R", 0.0});
}

TEST_CASE("fragment_name_selects_its_panel_and_crop_over_the_ini_crop") {
    // GlassOut fragment "CPT DCDU" = top half of panel DCDU_1; the ini crop (bottom half)
    // must be ignored, so the display shows only green.
    Harness h({.panel = "cpt dcdu",
               .welcome = R"({"type":"welcome","activeProfileId":"p","state":{"isAdmin":true},)"
                          R"("panels":[{"id":"DCDU_1","name":"DCDU","width":400,"height":300,)"
                          R"("gpuMatched":true}],"configs":[{"profiles":[{"id":"p","fragments":[)"
                          R"({"id":"f","name":"CPT DCDU","panelId":"DCDU_1","x":0,"y":0,)"
                          R"("width":400,"height":150}]}]}]})",
               .crop = Crop{0, 150, 400, 150}});
    REQUIRE(h.glassout.wait_for_text(R"("panelId":"DCDU_1")"));
    REQUIRE(h.glassout.send_binary(two_tone_frame("DCDU_1")));
    REQUIRE(h.esp.wait_for(wire::Type::Raw565, 1));
    const auto f = h.esp.received(wire::Type::Raw565)[0];
    // 400x150 fitted into 480x320 -> 480x180 at rows 70..249.
    for (const auto [x, y] : {std::pair{240, 160}, {20, 80}, {460, 240}}) {
        const size_t i = (static_cast<size_t>(y) * 480 + x) * 2;
        const uint16_t px = static_cast<uint16_t>(f.payload[i] | (f.payload[i + 1] << 8));
        CHECK(((px >> 5) & 0x3F) > 50);  // green
        CHECK((px >> 11) < 4);           // not red
    }
}
