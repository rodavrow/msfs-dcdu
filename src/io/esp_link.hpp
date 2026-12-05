// SPDX-License-Identifier: GPL-3.0-or-later
// TCP link to the JC3248W535C display (the display listens, the bridge dials).
// Not thread-safe: every method must be called from the same thread.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/send_policy.hpp"
#include "core/sim_link.hpp"  // ButtonEvent
#include "core/wire.hpp"

namespace dcdu {

class EspLink {
public:
    EspLink(std::string host, uint16_t port, Clock clock);
    ~EspLink();
    EspLink(const EspLink&) = delete;
    EspLink& operator=(const EspLink&) = delete;

    bool connected() const { return sock_ != kInvalid; }

    // Dials if not connected and the backoff (1 s doubling to 30 s) has elapsed.
    // Returns true when connected afterwards. Host may be an IP or a name.
    bool try_connect();
    void disconnect();

    // Header + payload. On any error the link is closed and false returned.
    bool send_image(wire::Type type, uint16_t width, uint16_t height,
                    std::span<const uint8_t> payload);
    bool send_heartbeat();

    // Returns button events received since the last call, waiting up to |wait_ms| for data
    // (0 = do not wait). A framing error (bad magic/version, unexpected payload) or the
    // display closing the connection closes the link.
    std::vector<ButtonEvent> poll_buttons(int wait_ms = 0);

private:
    static constexpr uintptr_t kInvalid = ~static_cast<uintptr_t>(0);

    std::string host_;
    uint16_t port_;
    Clock clock_;
    uintptr_t sock_ = kInvalid;  // SOCKET
    uint32_t seq_ = 0;
    int64_t next_attempt_ms_ = 0;
    int64_t backoff_ms_ = 0;
    int64_t connected_at_ms_ = 0;
    std::vector<uint8_t> rx_;

    bool send_all(const uint8_t* data, size_t len);
    void schedule_retry();
};

}  // namespace dcdu
