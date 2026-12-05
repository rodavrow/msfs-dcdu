// SPDX-License-Identifier: GPL-3.0-or-later
// msfs-dcdu [path\to\msfs-dcdu.ini]
// Without an argument the config is read from msfs-dcdu.ini next to the executable.
#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "app/app.hpp"
#include "io/log.hpp"
#include "io/sim_link_factory.hpp"

namespace {

std::atomic<bool> g_stop{false};
HANDLE g_stopped = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // set after a clean stop

BOOL WINAPI on_console_event(DWORD event) {
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT) {
        g_stop = true;
        // Closing the console window kills the process as soon as this handler returns,
        // so give the main loop a moment to close its connections first.
        if (event == CTRL_CLOSE_EVENT) WaitForSingleObject(g_stopped, 4000);
        return TRUE;
    }
    return FALSE;
}

int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::filesystem::path default_config_path() {
    wchar_t exe[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return std::filesystem::path(std::wstring(exe, n)).parent_path() / L"msfs-dcdu.ini";
}

}  // namespace

static int run_bridge(int argc, wchar_t** argv) {
    const std::filesystem::path path = argc > 1 ? std::filesystem::path(argv[1]) : default_config_path();
    std::ifstream file(path);
    if (!file) {
        std::fprintf(stderr,
                     "Cannot open %ls\nCopy msfs-dcdu.ini.example to msfs-dcdu.ini next to "
                     "msfs-dcdu.exe and edit it, or pass the config path as the first argument.\n",
                     path.c_str());
        return 2;
    }
    std::stringstream text;
    text << file.rdbuf();
    auto parsed = dcdu::parse_config(text.str());
    if (auto* errors = std::get_if<std::vector<dcdu::ConfigError>>(&parsed)) {
        std::fprintf(stderr, "Errors in %ls:\n", path.c_str());
        for (const auto& e : *errors) {
            if (e.line > 0) std::fprintf(stderr, "  line %d: %s\n", e.line, e.message.c_str());
            else std::fprintf(stderr, "  %s\n", e.message.c_str());
        }
        return 2;
    }
    const dcdu::Config cfg = std::get<dcdu::Config>(parsed);

    if (!dcdu::log::init(cfg.log_level, cfg.log_file))
        dcdu::log::warn("cannot open log file '%s', logging to the console only",
                        cfg.log_file.c_str());
    SetConsoleCtrlHandler(on_console_event, TRUE);

    dcdu::log::info("msfs-dcdu %s - config %ls", MSFS_DCDU_VERSION, path.c_str());
    dcdu::log::info("GlassOut %s:%u, panel '%s'; display %s:%u; simulator: %s",
                    cfg.glassout_host.c_str(), cfg.glassout_port, cfg.panel.c_str(),
                    cfg.esp_host.c_str(), cfg.esp_port, dcdu::sim_backend_name());
    dcdu::log::info("press Ctrl+C to quit");

    dcdu::App app(cfg, dcdu::make_sim_link(steady_ms), steady_ms);
    const int code = app.run(g_stop);
    dcdu::log::info("stopped");
    SetEvent(g_stopped);
    return code;
}

int wmain(int argc, wchar_t** argv) {
    try {
        return run_bridge(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "msfs-dcdu: fatal error: %s\n", e.what());
        SetEvent(g_stopped);
        return 1;
    }
}
