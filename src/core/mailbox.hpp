// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>

namespace dcdu {

// Single-slot hand-off between threads: put() replaces any value not yet taken, so the
// consumer always gets the newest frame and a slow display never builds a backlog.
template <class T>
class Mailbox {
public:
    void put(T value) {
        {
            std::lock_guard lock(mu_);
            slot_ = std::move(value);
        }
        cv_.notify_one();
    }

    std::optional<T> take() {
        std::lock_guard lock(mu_);
        std::optional<T> out = std::move(slot_);
        slot_.reset();
        return out;
    }

    // Waits until a value is present or |timeout| passes. True if a value is present.
    bool wait_for(std::chrono::milliseconds timeout) {
        std::unique_lock lock(mu_);
        return cv_.wait_for(lock, timeout, [&] { return slot_.has_value(); });
    }

private:
    std::mutex mu_;
    std::condition_variable cv_;
    std::optional<T> slot_;
};

}  // namespace dcdu
