// SPDX-License-Identifier: GPL-3.0-or-later
#include "fake_glassout.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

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

std::vector<uint8_t> sha1(const std::string& data) {
    std::vector<uint8_t> out(20);
    BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0,
               reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),
               static_cast<ULONG>(data.size()), out.data(), static_cast<ULONG>(out.size()));
    return out;
}

std::string base64(const std::vector<uint8_t>& in) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
        out += {tbl[v >> 18], tbl[(v >> 12) & 63], tbl[(v >> 6) & 63], tbl[v & 63]};
    }
    if (i + 1 == in.size()) {
        const uint32_t v = in[i] << 16;
        out += {tbl[v >> 18], tbl[(v >> 12) & 63], '=', '='};
    } else if (i + 2 == in.size()) {
        const uint32_t v = (in[i] << 16) | (in[i + 1] << 8);
        out += {tbl[v >> 18], tbl[(v >> 12) & 63], tbl[(v >> 6) & 63], '='};
    }
    return out;
}

}  // namespace

FakeGlassOut::FakeGlassOut() {
    ensure_winsock();
    SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(l, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || listen(l, 4) != 0)
        throw std::runtime_error("FakeGlassOut: bind/listen failed");
    int len = sizeof addr;
    getsockname(l, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    listener_ = l;
    thread_ = std::thread([this] { run(); });
}

FakeGlassOut::~FakeGlassOut() {
    stop_ = true;
    closesocket(static_cast<SOCKET>(listener_));
    drop_client();
    if (thread_.joinable()) thread_.join();
}

void FakeGlassOut::run() {
    while (!stop_) {
        const SOCKET c = accept(static_cast<SOCKET>(listener_), nullptr, nullptr);
        if (c == INVALID_SOCKET) return;
        if (!handshake(c)) {
            closesocket(c);
            continue;
        }
        client_ = c;
        ++clients_;
        cv_.notify_all();
        if (on_client) on_client(*this);
        serve(c);
        uintptr_t expected = c;
        if (client_.compare_exchange_strong(expected, kInvalid)) closesocket(c);
        cv_.notify_all();
    }
}

bool FakeGlassOut::handshake(uintptr_t sock) {
    const SOCKET s = static_cast<SOCKET>(sock);
    std::string req;
    char ch;
    while (req.find("\r\n\r\n") == std::string::npos) {
        if (recv(s, &ch, 1, 0) != 1 || req.size() > 8192) return false;
        req.push_back(ch);
    }
    const size_t sp1 = req.find(' '), sp2 = req.find(' ', sp1 + 1);
    {
        std::lock_guard lock(mu_);
        last_path_ = req.substr(sp1 + 1, sp2 - sp1 - 1);
    }
    std::string key;
    size_t pos = 0;
    while ((pos = req.find("\r\n", pos)) != std::string::npos) {
        pos += 2;
        const size_t colon = req.find(':', pos), eol = req.find("\r\n", pos);
        if (colon == std::string::npos || colon > eol) continue;
        std::string name = req.substr(pos, colon - pos);
        for (auto& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (name == "sec-websocket-key") {
            key = req.substr(colon + 1, eol - colon - 1);
            while (!key.empty() && key.front() == ' ') key.erase(0, 1);
        }
    }
    if (key.empty()) return false;
    const std::string accept = base64(sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
    const std::string resp =
        "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + accept + "\r\n\r\n";
    return send(s, resp.data(), static_cast<int>(resp.size()), 0) == static_cast<int>(resp.size());
}

void FakeGlassOut::serve(uintptr_t sock) {
    const SOCKET s = static_cast<SOCKET>(sock);
    for (;;) {
        uint8_t h[2];
        if (!recv_exact(s, h, 2)) return;
        const uint8_t opcode = h[0] & 0x0F;
        uint64_t len = h[1] & 0x7F;
        if (len == 126) {
            uint8_t e[2];
            if (!recv_exact(s, e, 2)) return;
            len = (e[0] << 8) | e[1];
        } else if (len == 127) {
            uint8_t e[8];
            if (!recv_exact(s, e, 8)) return;
            len = 0;
            for (int i = 0; i < 8; ++i) len = (len << 8) | e[i];
        }
        uint8_t mask[4] = {};
        if ((h[1] & 0x80) && !recv_exact(s, mask, 4)) return;
        std::vector<uint8_t> payload(static_cast<size_t>(len));
        if (len && !recv_exact(s, payload.data(), payload.size())) return;
        for (size_t i = 0; i < payload.size(); ++i) payload[i] ^= mask[i % 4];
        if (opcode == 0x8) {  // close: echo and end
            send_frame(0x8, payload.data(), payload.size());
            return;
        }
        if (opcode == 0x1) {
            {
                std::lock_guard lock(mu_);
                texts_.emplace_back(payload.begin(), payload.end());
            }
            cv_.notify_all();
        }
    }
}

bool FakeGlassOut::send_frame(uint8_t opcode, const uint8_t* data, size_t len) {
    const uintptr_t c = client_;
    if (c == kInvalid) return false;
    std::vector<uint8_t> f{static_cast<uint8_t>(0x80 | opcode)};
    if (len < 126) {
        f.push_back(static_cast<uint8_t>(len));
    } else if (len < 65536) {
        f.push_back(126);
        f.push_back(static_cast<uint8_t>(len >> 8));
        f.push_back(static_cast<uint8_t>(len));
    } else {
        f.push_back(127);
        for (int i = 7; i >= 0; --i) f.push_back(static_cast<uint8_t>(static_cast<uint64_t>(len) >> (8 * i)));
    }
    f.insert(f.end(), data, data + len);
    std::lock_guard lock(send_mu_);
    return send(static_cast<SOCKET>(c), reinterpret_cast<const char*>(f.data()),
                static_cast<int>(f.size()), 0) == static_cast<int>(f.size());
}

bool FakeGlassOut::send_text(const std::string& text) {
    return send_frame(0x1, reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

bool FakeGlassOut::send_binary(const std::vector<uint8_t>& data) {
    return send_frame(0x2, data.data(), data.size());
}

void FakeGlassOut::drop_client() {
    const uintptr_t c = client_.exchange(kInvalid);
    if (c != kInvalid) {
        shutdown(static_cast<SOCKET>(c), SD_BOTH);
        closesocket(static_cast<SOCKET>(c));
    }
    cv_.notify_all();
}

bool FakeGlassOut::wait_for_clients(int n, std::chrono::milliseconds timeout) {
    std::unique_lock lock(mu_);
    return cv_.wait_for(lock, timeout, [&] { return clients_ >= n; });
}

bool FakeGlassOut::wait_for_text(const std::string& needle, size_t from_index,
                                 std::chrono::milliseconds timeout) {
    std::unique_lock lock(mu_);
    return cv_.wait_for(lock, timeout, [&] {
        for (size_t i = from_index; i < texts_.size(); ++i)
            if (texts_[i].find(needle) != std::string::npos) return true;
        return false;
    });
}

std::vector<std::string> FakeGlassOut::texts() {
    std::lock_guard lock(mu_);
    return texts_;
}

std::string FakeGlassOut::last_request_path() {
    std::lock_guard lock(mu_);
    return last_path_;
}

}  // namespace dcdu::test
