// SPDX-License-Identifier: GPL-3.0-or-later
#include <doctest.h>

#include <condition_variable>
#include <mutex>

#include "fake_glassout.hpp"
#include "io/glassout_client.hpp"

using namespace dcdu;
using namespace std::chrono_literals;

namespace {

// Collects client callbacks so tests can wait on them.
struct Recorder {
    std::mutex mu;
    std::condition_variable cv;
    std::vector<glassout::Message> messages;
    std::vector<std::string> frame_ids;
    std::vector<size_t> frame_jpeg_sizes;
    std::vector<bool> connection_changes;
    std::vector<std::string> bad;

    GlassOutEvents events() {
        return {
            [this](const glassout::Message& m) { push([&] { messages.push_back(m); }); },
            [this](const glassout::Frame& f) {
                push([&] {
                    frame_ids.push_back(f.panel_id);
                    frame_jpeg_sizes.push_back(f.jpeg.size());
                });
            },
            [this](bool up) { push([&] { connection_changes.push_back(up); }); },
            [this](const std::string& e) { push([&] { bad.push_back(e); }); },
        };
    }
    template <class F>
    void push(F f) {
        {
            std::lock_guard lock(mu);
            f();
        }
        cv.notify_all();
    }
    template <class Pred>
    bool wait(Pred pred) {
        std::unique_lock lock(mu);
        return cv.wait_for(lock, 5s, pred);
    }
};

Config config_for(uint16_t port) {
    Config c;
    c.glassout_port = port;
    c.panel = "DCDU";
    c.esp_host = "127.0.0.1";
    c.app_key = "demo key&1";
    return c;
}

std::vector<uint8_t> frame_bytes(const std::string& id, size_t jpeg_len) {
    std::vector<uint8_t> b{static_cast<uint8_t>(id.size())};
    b.insert(b.end(), id.begin(), id.end());
    b.resize(b.size() + 16, 0);
    b.resize(b.size() + jpeg_len, 0xAA);
    return b;
}

}  // namespace

TEST_CASE("ws_path_is_url_encoded") {
    Config c = config_for(1);
    c.connection_type = ConnectionType::Process;
    CHECK(glassout_ws_path(c) ==
          L"/ws?name=msfs-dcdu-bridge&appKey=demo%20key%261&connectionType=process");
}

TEST_CASE("client_receives_welcome_and_frames_and_sends_text") {
    test::FakeGlassOut server;
    server.on_client = [](test::FakeGlassOut& s) {
        s.send_text(R"({"type":"welcome","clientId":"c1","state":{},"panels":[],"configs":[]})");
    };
    Recorder rec;
    GlassOutClient client(config_for(server.port()), rec.events());
    client.start();
    REQUIRE(rec.wait([&] { return !rec.messages.empty(); }));
    CHECK(std::holds_alternative<glassout::Welcome>(rec.messages[0]));
    CHECK(server.last_request_path() ==
          "/ws?name=msfs-dcdu-bridge&appKey=demo%20key%261&connectionType=viewer");

    REQUIRE(server.send_binary(frame_bytes("DCDU", 100000)));  // > 64 KiB: 64-bit length
    REQUIRE(rec.wait([&] { return !rec.frame_ids.empty(); }));
    CHECK(rec.frame_ids[0] == "DCDU");
    CHECK(rec.frame_jpeg_sizes[0] == 100000);

    REQUIRE(client.send_text(glassout::make_subscribe("DCDU", 10)));
    CHECK(server.wait_for_text("subscribe.panel"));
    client.stop();
}

TEST_CASE("bad_messages_are_reported_not_fatal") {
    test::FakeGlassOut server;
    Recorder rec;
    GlassOutClient client(config_for(server.port()), rec.events());
    client.start();
    REQUIRE(server.wait_for_clients(1));
    REQUIRE(rec.wait([&] { return !rec.connection_changes.empty(); }));
    server.send_text("{garbage");
    server.send_binary({0x05, 'a'});  // truncated frame
    server.send_text(R"({"type":"heartbeat"})");
    REQUIRE(rec.wait([&] { return rec.bad.size() == 2 && rec.messages.size() == 1; }));
    client.stop();
}

TEST_CASE("client_reconnects_after_the_engine_drops") {
    test::FakeGlassOut server;
    Recorder rec;
    GlassOutClient client(config_for(server.port()), rec.events());
    client.start();
    REQUIRE(server.wait_for_clients(1));
    REQUIRE(rec.wait([&] { return rec.connection_changes.size() == 1; }));
    server.drop_client();
    REQUIRE(server.wait_for_clients(2));
    REQUIRE(rec.wait([&] { return rec.connection_changes.size() == 3; }));
    CHECK(rec.connection_changes == std::vector<bool>{true, false, true});
    client.stop();
}

TEST_CASE("send_without_connection_returns_false_and_stop_is_idempotent") {
    Recorder rec;
    GlassOutClient client(config_for(1), rec.events());
    CHECK_FALSE(client.send_text("{}"));
    client.start();
    client.stop();
    client.stop();
}
