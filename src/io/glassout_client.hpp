// SPDX-License-Identifier: GPL-3.0-or-later
// WebSocket client for the GlassOut engine (WinHTTP). Runs its own receive thread and
// reconnects with backoff (100 ms doubling to 5 s) until stop() is called.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "core/config.hpp"
#include "core/glassout_protocol.hpp"

namespace dcdu {

struct GlassOutEvents {
    std::function<void(const glassout::Message&)> on_message;
    std::function<void(const glassout::Frame&)> on_frame;  // jpeg span valid during the call
    std::function<void(bool connected)> on_connection;
    std::function<void(const std::string& error)> on_bad_message;  // unparseable text/binary
};

// "/ws?name=msfs-dcdu-bridge&appKey=<key>&connectionType=viewer|process", URL-encoded.
std::wstring glassout_ws_path(const Config& cfg);

class GlassOutClient {
public:
    GlassOutClient(const Config& cfg, GlassOutEvents events);
    ~GlassOutClient();  // calls stop()
    GlassOutClient(const GlassOutClient&) = delete;
    GlassOutClient& operator=(const GlassOutClient&) = delete;

    void start();
    void stop();
    // Sends a text message if connected; returns false otherwise. Thread-safe.
    bool send_text(const std::string& json);

private:
    std::wstring host_;
    uint16_t port_;
    std::wstring path_;
    GlassOutEvents events_;

    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::mutex mu_;  // guards ws_ handle use for send/close
    std::condition_variable cv_;
    void* session_ = nullptr;
    void* ws_ = nullptr;

    void run();
    bool connect_once();
    void receive_loop();
    void close_ws();
};

}  // namespace dcdu
