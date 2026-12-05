// SPDX-License-Identifier: GPL-3.0-or-later
#include "fake_esp.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <stdexcept>

#include "io/winsock.hpp"

namespace dcdu::test {
namespace {

bool recv_exact(SOCKET s, uint8_t* buf, size_t n) {
    size_t got = 0;
    while (got < n) {
        const int r = recv(s, reinterpret_cast<char*>(buf + got), static_cast<int>(n - got), 0);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

}  // namespace

FakeEsp::FakeEsp() {
    ensure_winsock();
    SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(l, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || listen(l, 4) != 0)
        throw std::runtime_error("FakeEsp: bind/listen failed");
    int len = sizeof addr;
    getsockname(l, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    listener_ = l;
    thread_ = std::thread([this] { run(); });
}

FakeEsp::~FakeEsp() {
    stop_ = true;
    closesocket(static_cast<SOCKET>(listener_));
    close_client();
    if (thread_.joinable()) thread_.join();
}

void FakeEsp::run() {
    while (!stop_) {
        const SOCKET c = accept(static_cast<SOCKET>(listener_), nullptr, nullptr);
        if (c == INVALID_SOCKET) return;
        client_ = c;
        ++connections_;
        cv_.notify_all();
        serve(c);
        const uintptr_t mine = c;
        uintptr_t expected = mine;
        if (client_.compare_exchange_strong(expected, kInvalid)) closesocket(c);
        cv_.notify_all();
    }
}

// Mirrors the firmware loop: read header; heartbeat has no payload; raw565 payload must be
// exactly w*h*2; JPEG payload must be 1..64 KiB; anything else drops the connection.
void FakeEsp::serve(uintptr_t client) {
    const SOCKET s = static_cast<SOCKET>(client);
    for (;;) {
        uint8_t hdr[wire::kHeaderSize];
        if (!recv_exact(s, hdr, sizeof hdr)) return;
        const auto parsed = wire::parse(hdr);
        if (!std::holds_alternative<wire::Header>(parsed)) return;
        const auto h = std::get<wire::Header>(parsed);
        ReceivedFrame f{h.type, h.seq, h.width, h.height, {}};
        if (h.type == wire::Type::Raw565) {
            if (h.width == 0 || h.height == 0 ||
                h.payload_len != static_cast<uint32_t>(h.width) * h.height * 2)
                return;
        } else if (h.type == wire::Type::Jpeg) {
            if (h.payload_len == 0 || h.payload_len > 64 * 1024) return;
        } else if (h.type != wire::Type::Heartbeat || h.payload_len != 0) {
            return;
        }
        f.payload.resize(h.payload_len);
        if (h.payload_len && !recv_exact(s, f.payload.data(), f.payload.size())) return;
        {
            std::lock_guard lock(mu_);
            frames_.push_back(std::move(f));
        }
        cv_.notify_all();
    }
}

bool FakeEsp::wait_for(wire::Type type, size_t n, std::chrono::milliseconds timeout) {
    std::unique_lock lock(mu_);
    return cv_.wait_for(lock, timeout, [&] {
        size_t count = 0;
        for (const auto& f : frames_) count += f.type == type ? 1 : 0;
        return count >= n;
    });
}

bool FakeEsp::wait_for_connections(int n, std::chrono::milliseconds timeout) {
    std::unique_lock lock(mu_);
    return cv_.wait_for(lock, timeout, [&] { return connections_ >= n; });
}

bool FakeEsp::wait_for_disconnect(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mu_);
    return cv_.wait_for(lock, timeout, [&] { return client_ == kInvalid; });
}

std::vector<ReceivedFrame> FakeEsp::received(wire::Type type) {
    std::lock_guard lock(mu_);
    std::vector<ReceivedFrame> out;
    for (const auto& f : frames_)
        if (f.type == type) out.push_back(f);
    return out;
}

void FakeEsp::send_button(uint8_t id, bool pressed) {
    const auto hdr = wire::pack({wire::Type::Button, ++seq_, id, pressed ? uint16_t{1} : uint16_t{0}, 0});
    send_raw(std::vector<uint8_t>(hdr.begin(), hdr.end()));
}

void FakeEsp::send_raw(const std::vector<uint8_t>& bytes) {
    const uintptr_t c = client_;
    if (c == kInvalid) return;
    send(static_cast<SOCKET>(c), reinterpret_cast<const char*>(bytes.data()),
         static_cast<int>(bytes.size()), 0);
}

void FakeEsp::close_client() {
    const uintptr_t c = client_.exchange(kInvalid);
    if (c != kInvalid) {
        shutdown(static_cast<SOCKET>(c), SD_BOTH);
        closesocket(static_cast<SOCKET>(c));
    }
    cv_.notify_all();
}

}  // namespace dcdu::test
