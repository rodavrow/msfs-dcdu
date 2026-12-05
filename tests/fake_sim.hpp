// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/sim_link.hpp"

namespace dcdu::test {

class FakeSim : public SimLink {
public:
    bool up = true;

    void poll() override {}
    bool connected() const override { return up; }
    bool set_lvar(const std::string& name, double value) override {
        if (!up) return false;
        std::lock_guard lock(mu_);
        writes_.emplace_back(name, value);
        return true;
    }
    std::vector<std::pair<std::string, double>> writes() {
        std::lock_guard lock(mu_);
        return writes_;
    }

private:
    std::mutex mu_;
    std::vector<std::pair<std::string, double>> writes_;
};

}  // namespace dcdu::test
