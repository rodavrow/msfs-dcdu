// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/sim_link.hpp"

namespace dcdu::test {

class FakeSim : public SimLink {
public:
    std::atomic<bool> up{true};

    void poll() override {}
    bool connected() const override { return up; }
    bool set_lvar(const std::string& name, double value) override {
        if (!up) return false;
        {
            std::lock_guard lock(mu_);
            writes_.emplace_back(name, value);
        }
        cv_.notify_all();
        return true;
    }
    std::vector<std::pair<std::string, double>> writes() {
        std::lock_guard lock(mu_);
        return writes_;
    }
    bool wait_for_writes(size_t n, std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
        std::unique_lock lock(mu_);
        return cv_.wait_for(lock, timeout, [&] { return writes_.size() >= n; });
    }

private:
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<std::pair<std::string, double>> writes_;
};

}  // namespace dcdu::test
