// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal WebSocket server standing in for the GlassOut engine in tests (RFC 6455 subset:
// handshake, unfragmented text/binary/close frames, masked client frames).
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace dcdu::test {

class FakeGlassOut {
public:
    FakeGlassOut();
    ~FakeGlassOut();

    uint16_t port() const { return port_; }

    bool wait_for_clients(int n, std::chrono::milliseconds timeout = std::chrono::seconds(5));
    // Waits until a received text message contains |needle|; counts from |from_index|.
    bool wait_for_text(const std::string& needle, size_t from_index = 0,
                       std::chrono::milliseconds timeout = std::chrono::seconds(5));
    std::vector<std::string> texts();
    std::string last_request_path();
    int clients() const { return clients_.load(); }

    bool send_text(const std::string& text);
    bool send_binary(const std::vector<uint8_t>& data);
    void drop_client();  // closes the TCP connection without a close frame

    // Called on the server thread right after each handshake (e.g. to send "welcome").
    std::function<void(FakeGlassOut&)> on_client;

private:
    static constexpr uintptr_t kInvalid = ~static_cast<uintptr_t>(0);
    uintptr_t listener_ = kInvalid;
    std::atomic<uintptr_t> client_{kInvalid};
    uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> clients_{0};
    std::thread thread_;
    std::mutex mu_;
    std::mutex send_mu_;
    std::condition_variable cv_;
    std::vector<std::string> texts_;
    std::string last_path_;

    void run();
    bool handshake(uintptr_t s);
    void serve(uintptr_t s);
    bool send_frame(uint8_t opcode, const uint8_t* data, size_t len);
};

}  // namespace dcdu::test
