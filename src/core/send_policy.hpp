// SPDX-License-Identifier: GPL-3.0-or-later
// When to send a frame to the display, and when a heartbeat is due. Pure logic; time is
// injected so it can be tested without sleeping.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>

#include "core/image.hpp"

namespace dcdu {

using Clock = std::function<int64_t()>;  // milliseconds, monotonic

constexpr int kTileSize = 32;  // 480x320 -> 15 x 10 tiles
constexpr int64_t kHeartbeatIntervalMs = 2000;

// Number of 32x32 tiles in which at least one pixel differs by more than |tolerance|
// (0-255, compared per channel after expanding RGB565 to 8 bits).
int changed_tiles(const Frame565& a, const Frame565& b, int tolerance);

class SendPolicy {
public:
    SendPolicy(Clock clock, int min_interval_ms, int full_refresh_s, int tolerance);

    // The display link (re)connected: the next frame is sent regardless of timing.
    void on_connected();
    // True when |candidate| should be sent now. The caller then sends it and calls mark_sent.
    bool should_send(const Frame565& candidate) const;
    void mark_sent(const Frame565& frame);

    bool heartbeat_due() const;
    void mark_any_tx();  // any bytes sent to the display (frame or heartbeat)

private:
    Clock clock_;
    int64_t min_interval_ms_;
    int64_t full_refresh_ms_;
    int tolerance_;
    bool force_ = true;
    std::optional<Frame565> last_;
    int64_t last_send_ms_ = 0;
    int64_t last_tx_ms_ = 0;
};

}  // namespace dcdu
