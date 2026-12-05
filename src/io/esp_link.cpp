// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/esp_link.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>

#include "io/log.hpp"
#include "io/winsock.hpp"

namespace dcdu {
namespace {

constexpr int64_t kBackoffStartMs = 1000;
constexpr int64_t kBackoffMaxMs = 30000;
constexpr int64_t kStableLinkMs = 10000;  // a link this old counts as healthy
constexpr int kConnectTimeoutMs = 2000;
constexpr DWORD kSendTimeoutMs = 3000;  // a 307 KB frame needs well under this on Wi-Fi

// Non-blocking connect with a timeout, then back to blocking mode.
SOCKET dial(const addrinfo* ai) {
    SOCKET s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (s == INVALID_SOCKET) return INVALID_SOCKET;
    u_long nonblocking = 1;
    ioctlsocket(s, FIONBIO, &nonblocking);
    if (connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen)) != 0 &&
        WSAGetLastError() != WSAEWOULDBLOCK) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    fd_set writable, failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(s, &writable);
    FD_SET(s, &failed);
    timeval tv{kConnectTimeoutMs / 1000, (kConnectTimeoutMs % 1000) * 1000};
    if (select(0, nullptr, &writable, &failed, &tv) != 1 || FD_ISSET(s, &failed)) {
        closesocket(s);
        return INVALID_SOCKET;
    }
    nonblocking = 0;
    ioctlsocket(s, FIONBIO, &nonblocking);
    BOOL nodelay = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay),
               sizeof nodelay);
    DWORD timeout = kSendTimeoutMs;
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout),
               sizeof timeout);
    return s;
}

}  // namespace

EspLink::EspLink(std::string host, uint16_t port, Clock clock)
    : host_(std::move(host)), port_(port), clock_(std::move(clock)) {
    ensure_winsock();
}

EspLink::~EspLink() { disconnect(); }

void EspLink::schedule_retry() {
    backoff_ms_ = backoff_ms_ == 0 ? kBackoffStartMs : std::min(backoff_ms_ * 2, kBackoffMaxMs);
    next_attempt_ms_ = clock_() + backoff_ms_;
}

bool EspLink::try_connect() {
    if (connected()) return true;
    if (clock_() < next_attempt_ms_) return false;

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* list = nullptr;
    const std::string port = std::to_string(port_);
    if (getaddrinfo(host_.c_str(), port.c_str(), &hints, &list) != 0 || !list) {
        log::verbose("display: cannot resolve '%s'", host_.c_str());
        schedule_retry();
        return false;
    }
    SOCKET s = INVALID_SOCKET;
    for (const addrinfo* ai = list; ai && s == INVALID_SOCKET; ai = ai->ai_next) s = dial(ai);
    freeaddrinfo(list);
    if (s == INVALID_SOCKET) {
        schedule_retry();
        log::verbose("display: %s:%u not reachable, retry in %lld ms", host_.c_str(), port_,
                     static_cast<long long>(backoff_ms_));
        return false;
    }
    sock_ = s;
    connected_at_ms_ = clock_();
    rx_.clear();
    return true;
}

void EspLink::disconnect() {
    if (!connected()) return;
    closesocket(static_cast<SOCKET>(sock_));
    sock_ = kInvalid;
    rx_.clear();
    // Wait before redialling. A link that died soon after connecting (e.g. the display is
    // busy with another client and drops us) keeps growing the backoff instead of
    // reconnecting in a tight loop; a link that lived a while starts again at 1 s.
    if (clock_() - connected_at_ms_ >= kStableLinkMs) backoff_ms_ = 0;
    schedule_retry();
}

bool EspLink::send_all(const uint8_t* data, size_t len) {
    while (len > 0) {
        const int chunk = static_cast<int>(std::min<size_t>(len, 64 * 1024));
        const int n = send(static_cast<SOCKET>(sock_), reinterpret_cast<const char*>(data), chunk, 0);
        if (n <= 0) {
            log::warn("display: send failed (error %d), closing link", WSAGetLastError());
            disconnect();
            return false;
        }
        data += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

bool EspLink::send_image(wire::Type type, uint16_t width, uint16_t height,
                         std::span<const uint8_t> payload) {
    if (!connected()) return false;
    const auto hdr =
        wire::pack({type, ++seq_, width, height, static_cast<uint32_t>(payload.size())});
    return send_all(hdr.data(), hdr.size()) && send_all(payload.data(), payload.size());
}

bool EspLink::send_heartbeat() {
    if (!connected()) return false;
    const auto hdr = wire::pack({wire::Type::Heartbeat, ++seq_, 0, 0, 0});
    return send_all(hdr.data(), hdr.size());
}

std::vector<ButtonEvent> EspLink::poll_buttons(int wait_ms) {
    std::vector<ButtonEvent> events;
    if (!connected()) return events;
    const SOCKET s = static_cast<SOCKET>(sock_);

    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(s, &readable);
    timeval tv{wait_ms / 1000, (wait_ms % 1000) * 1000};
    if (select(0, &readable, nullptr, nullptr, &tv) != 1) return events;

    uint8_t buf[512];
    const int n = recv(s, reinterpret_cast<char*>(buf), sizeof buf, 0);
    if (n <= 0) {
        log::info("display: connection closed by the display");
        disconnect();
        return events;
    }
    rx_.insert(rx_.end(), buf, buf + n);

    while (rx_.size() >= wire::kHeaderSize) {
        const auto parsed = wire::parse(rx_.data());
        if (!std::holds_alternative<wire::Header>(parsed)) {
            log::warn("display: unexpected data (bad header), closing link");
            disconnect();
            return events;
        }
        const auto h = std::get<wire::Header>(parsed);
        if (h.payload_len != 0) {
            log::warn("display: unexpected payload on type 0x%02x, closing link",
                      static_cast<unsigned>(h.type));
            disconnect();
            return events;
        }
        if (h.type == wire::Type::Button && h.width <= 0xFF) {
            events.push_back({static_cast<uint8_t>(h.width), h.height != 0});
        } else {
            log::verbose("display: ignoring message type 0x%02x", static_cast<unsigned>(h.type));
        }
        rx_.erase(rx_.begin(), rx_.begin() + wire::kHeaderSize);
    }
    return events;
}

}  // namespace dcdu
