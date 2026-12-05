// SPDX-License-Identifier: GPL-3.0-or-later
#include "io/log.hpp"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>

namespace dcdu::log {
namespace {

std::mutex g_mu;
LogLevel g_level = LogLevel::Normal;
FILE* g_file = nullptr;

void write(const char* tag, const char* fmt, va_list args) {
    char msg[1024];
    std::vsnprintf(msg, sizeof msg, fmt, args);

    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        now.time_since_epoch()) % 1000;
    std::tm local{};
    localtime_s(&local, &t);
    char stamp[32];
    std::snprintf(stamp, sizeof stamp, "%02d:%02d:%02d.%03d", local.tm_hour, local.tm_min,
                  local.tm_sec, static_cast<int>(ms.count()));

    std::lock_guard lock(g_mu);
    std::fprintf(stdout, "%s %s%s\n", stamp, tag, msg);
    std::fflush(stdout);
    if (g_file) {
        std::fprintf(g_file, "%s %s%s\n", stamp, tag, msg);
        std::fflush(g_file);
    }
}

}  // namespace

bool init(LogLevel level, const std::string& file) {
    std::lock_guard lock(g_mu);
    g_level = level;
    if (g_file) {
        std::fclose(g_file);
        g_file = nullptr;
    }
    if (file.empty()) return true;
    return fopen_s(&g_file, file.c_str(), "a") == 0 && g_file != nullptr;
}

void info(const char* fmt, ...) {
    if (g_level == LogLevel::Quiet) return;
    va_list args;
    va_start(args, fmt);
    write("", fmt, args);
    va_end(args);
}

void warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    write("WARN ", fmt, args);
    va_end(args);
}

void verbose(const char* fmt, ...) {
    if (g_level != LogLevel::Verbose) return;
    va_list args;
    va_start(args, fmt);
    write("", fmt, args);
    va_end(args);
}

}  // namespace dcdu::log
