// SPDX-License-Identifier: GPL-3.0-or-later
// Test double for the JC3248W535C firmware's TCP side: listens on 127.0.0.1, accepts one
// client at a time and enforces the same framing rules as plugin-xte-dcdu main.cpp.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

#include "core/wire.hpp"

namespace dcdu::test {

struct ReceivedFrame {
    wire::Type type;
    uint32_t seq;
    uint16_t width, height;
    std::vector<uint8_t> payload;
};

class FakeEsp {
public:
    FakeEsp();  // starts listening on an ephemeral port
    ~FakeEsp();

    uint16_t port() const { return port_; }

    // Wait (up to |timeout|) until at least |n| messages of |type| arrived.
    bool wait_for(wire::Type type, size_t n,
                  std::chrono::milliseconds timeout = std::chrono::seconds(5));
    bool wait_for_connections(int n, std::chrono::milliseconds timeout = std::chrono::seconds(5));
    bool wait_for_disconnect(std::chrono::milliseconds timeout = std::chrono::seconds(5));

    std::vector<ReceivedFrame> received(wire::Type type);
    int connections() const { return connections_.load(); }
    bool client_connected() const { return client_ != kInvalid; }

    void send_button(uint8_t id, bool pressed);
    void send_raw(const std::vector<uint8_t>& bytes);
    void close_client();

private:
    static constexpr uintptr_t kInvalid = ~static_cast<uintptr_t>(0);
    uintptr_t listener_ = kInvalid;
    std::atomic<uintptr_t> client_{kInvalid};
    uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> connections_{0};
    std::thread thread_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<ReceivedFrame> frames_;
    uint32_t seq_ = 0;

    void run();
    void serve(uintptr_t client);
};

}  // namespace dcdu::test
