// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/glassout_client.hpp"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <vector>

#include "io/log.hpp"

namespace dcdu {
namespace {

constexpr int kBackoffStartMs = 100;
constexpr int kBackoffMaxMs = 5000;
// The engine sends a heartbeat about every 10 s; 30 s of silence means it is gone.
constexpr int kReceiveTimeoutMs = 30000;
constexpr DWORD kUpgradeTimeoutMs = 3000;
constexpr size_t kMaxMessageBytes = 16 * 1024 * 1024;  // far above any panel frame

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::wstring url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::wstring out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<wchar_t>(c));
        } else {
            out.push_back(L'%');
            out.push_back(static_cast<wchar_t>(hex[c >> 4]));
            out.push_back(static_cast<wchar_t>(hex[c & 0xF]));
        }
    }
    return out;
}

}  // namespace

std::wstring glassout_ws_path(const Config& cfg) {
    return L"/ws?name=msfs-dcdu-bridge&appKey=" + url_encode(cfg.app_key) + L"&connectionType=" +
           (cfg.connection_type == ConnectionType::Process ? L"process" : L"viewer");
}

GlassOutClient::GlassOutClient(const Config& cfg, GlassOutEvents events)
    : host_(widen(cfg.glassout_host)),
      port_(cfg.glassout_port),
      path_(glassout_ws_path(cfg)),
      events_(std::move(events)) {}

GlassOutClient::~GlassOutClient() { stop(); }

void GlassOutClient::start() {
    if (thread_.joinable()) return;
    stop_ = false;
    session_ = WinHttpOpen(L"msfs-dcdu-bridge/" MSFS_DCDU_VERSION_W, WINHTTP_ACCESS_TYPE_NO_PROXY,
                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session_) {
        log::warn("GlassOut: WinHTTP unavailable (error %lu)", GetLastError());
        return;
    }
    WinHttpSetTimeouts(session_, 3000, 3000, 5000, kReceiveTimeoutMs);
    thread_ = std::thread([this] { run(); });
}

void GlassOutClient::stop() {
    stop_ = true;
    cv_.notify_all();
    close_ws();
    if (thread_.joinable()) thread_.join();
    if (session_) {
        WinHttpCloseHandle(session_);
        session_ = nullptr;
    }
}

bool GlassOutClient::send_text(const std::string& json) {
    std::lock_guard lock(mu_);
    if (!ws_) return false;
    return WinHttpWebSocketSend(ws_, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                                const_cast<char*>(json.data()),
                                static_cast<DWORD>(json.size())) == NO_ERROR;
}

void GlassOutClient::close_ws() {
    std::lock_guard lock(mu_);
    if (ws_) {
        WinHttpCloseHandle(ws_);  // also cancels a receive blocked on this handle
        ws_ = nullptr;
    }
}

void GlassOutClient::run() {
    int backoff = kBackoffStartMs;
    bool failure_reported = false;
    while (!stop_) {
        if (connect_once()) {
            backoff = kBackoffStartMs;
            failure_reported = false;
            if (events_.on_connection) events_.on_connection(true);
            receive_loop();
            close_ws();
            if (events_.on_connection) events_.on_connection(false);
            if (stop_) break;
        } else {
            if (!failure_reported && !stop_) {
                log::info("GlassOut: engine not reachable on port %u (is GlassOut running?), "
                          "retrying", port_);
                failure_reported = true;
            }
            backoff = std::min(backoff * 2, kBackoffMaxMs);
        }
        std::unique_lock lock(mu_);
        cv_.wait_for(lock, std::chrono::milliseconds(backoff), [&] { return stop_.load(); });
    }
}

bool GlassOutClient::connect_once() {
    HINTERNET connect = WinHttpConnect(session_, host_.c_str(), port_, 0);
    if (!connect) return false;
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", path_.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    // Bound the wait for the upgrade response so stop() is never stuck behind a hung engine
    // for the full 30 s receive timeout.
    DWORD response_timeout = kUpgradeTimeoutMs;
    bool ok = request && WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) &&
              WinHttpSetOption(request, WINHTTP_OPTION_RECEIVE_RESPONSE_TIMEOUT, &response_timeout,
                               sizeof response_timeout) &&
              WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA,
                                 0, 0, 0) &&
              WinHttpReceiveResponse(request, nullptr);
    if (ok) {
        DWORD status = 0, size = sizeof status;
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        ok = status == 101;
        if (!ok) log::warn("GlassOut: WebSocket upgrade refused (HTTP %lu)", status);
    }
    HINTERNET ws = ok ? WinHttpWebSocketCompleteUpgrade(request, 0) : nullptr;
    if (request) WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);  // the WebSocket handle stays valid on its own
    if (!ws) return false;
    std::lock_guard lock(mu_);
    if (stop_) {
        WinHttpCloseHandle(ws);
        return false;
    }
    ws_ = ws;
    return true;
}

void GlassOutClient::receive_loop() {
    HINTERNET ws;
    {
        std::lock_guard lock(mu_);
        ws = ws_;
    }
    std::vector<uint8_t> msg;
    std::vector<uint8_t> chunk(64 * 1024);
    while (!stop_) {
        DWORD read = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
        const DWORD err = WinHttpWebSocketReceive(ws, chunk.data(), static_cast<DWORD>(chunk.size()),
                                                  &read, &type);
        if (err != NO_ERROR) {
            if (!stop_) log::info("GlassOut: connection lost (error %lu)", err);
            return;
        }
        if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            log::info("GlassOut: engine closed the connection");
            return;
        }
        if (msg.size() + read > kMaxMessageBytes) {
            log::warn("GlassOut: message larger than %zu MB, reconnecting", kMaxMessageBytes >> 20);
            return;
        }
        msg.insert(msg.end(), chunk.begin(), chunk.begin() + read);
        if (type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE ||
            type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE)
            continue;

        if (type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) {
            if (const auto f = glassout::parse_frame(msg)) {
                if (events_.on_frame) events_.on_frame(*f);
            } else if (events_.on_bad_message) {
                events_.on_bad_message("truncated binary frame (" + std::to_string(msg.size()) +
                                       " bytes)");
            }
        } else {
            const std::string_view text(reinterpret_cast<const char*>(msg.data()), msg.size());
            const auto parsed = glassout::parse_message(text);
            if (const auto* m = std::get_if<glassout::Message>(&parsed)) {
                if (events_.on_message) events_.on_message(*m);
            } else if (events_.on_bad_message) {
                events_.on_bad_message(std::get<std::string>(parsed));
            }
        }
        msg.clear();
    }
}

}  // namespace dcdu
