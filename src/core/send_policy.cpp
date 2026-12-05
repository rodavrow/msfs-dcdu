// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/send_policy.hpp"

#include <cstdlib>

namespace dcdu {
namespace {

bool differs(uint16_t a, uint16_t b, int tolerance) {
    if (a == b) return false;
    const int ar = ((a >> 11) & 0x1F) << 3, br = ((b >> 11) & 0x1F) << 3;
    const int ag = ((a >> 5) & 0x3F) << 2, bg = ((b >> 5) & 0x3F) << 2;
    const int ab = (a & 0x1F) << 3, bb = (b & 0x1F) << 3;
    return std::abs(ar - br) > tolerance || std::abs(ag - bg) > tolerance ||
           std::abs(ab - bb) > tolerance;
}

}  // namespace

int changed_tiles(const Frame565& a, const Frame565& b, int tolerance) {
    int count = 0;
    for (int ty = 0; ty < kOutH; ty += kTileSize) {
        for (int tx = 0; tx < kOutW; tx += kTileSize) {
            bool changed = false;
            for (int y = ty; y < ty + kTileSize && y < kOutH && !changed; ++y) {
                const size_t row = static_cast<size_t>(y) * kOutW;
                for (int x = tx; x < tx + kTileSize && x < kOutW; ++x) {
                    if (differs(a[row + x], b[row + x], tolerance)) {
                        changed = true;
                        break;
                    }
                }
            }
            count += changed ? 1 : 0;
        }
    }
    return count;
}

SendPolicy::SendPolicy(Clock clock, int min_interval_ms, int full_refresh_s, int tolerance)
    : clock_(std::move(clock)),
      min_interval_ms_(min_interval_ms),
      full_refresh_ms_(static_cast<int64_t>(full_refresh_s) * 1000),
      tolerance_(tolerance),
      last_tx_ms_(clock_()) {}

void SendPolicy::on_connected() { force_ = true; }

bool SendPolicy::should_send(const Frame565& candidate) const {
    if (force_ || !last_) return true;
    const int64_t since = clock_() - last_send_ms_;
    if (since < min_interval_ms_) return false;
    if (since >= full_refresh_ms_) return true;
    return changed_tiles(*last_, candidate, tolerance_) > 0;
}

void SendPolicy::mark_sent(const Frame565& frame) {
    last_ = frame;
    force_ = false;
    last_send_ms_ = clock_();
    last_tx_ms_ = last_send_ms_;
}

bool SendPolicy::heartbeat_due() const { return clock_() - last_tx_ms_ >= kHeartbeatIntervalMs; }

void SendPolicy::mark_any_tx() { last_tx_ms_ = clock_(); }

}  // namespace dcdu
