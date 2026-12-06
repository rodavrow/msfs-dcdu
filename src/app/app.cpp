// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/app.hpp"

#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "core/glassout_protocol.hpp"
#include "core/image.hpp"
#include "core/jpeg_codec.hpp"
#include "core/mailbox.hpp"
#include "core/panel_select.hpp"
#include "io/esp_link.hpp"
#include "io/glassout_client.hpp"
#include "io/log.hpp"

namespace dcdu {
namespace {

constexpr int kLoopWaitMs = 50;  // main loop cadence: button latency and send re-checks
constexpr int64_t kStatsIntervalMs = 10000;

const char* outcome_text(DispatchOutcome o) {
    switch (o) {
        case DispatchOutcome::Written: return "written";
        case DispatchOutcome::WriteFailed: return "write FAILED";
        case DispatchOutcome::NotMapped: return "not mapped";
        case DispatchOutcome::NoReleaseWrite: return "no release write";
        case DispatchOutcome::SimDisconnected: return "simulator not connected, dropped";
    }
    return "?";
}

}  // namespace

struct App::Impl {
    Config cfg;
    std::unique_ptr<SimLink> sim;
    Clock clock;
    EspLink esp;
    SendPolicy policy;
    Mailbox<Frame565> frames;
    std::unique_ptr<GlassOutClient> glassout;

    // GlassOut-thread state.
    std::mutex mu;
    std::string subscribed_id;
    std::optional<Crop> active_crop;  // the fragment's rectangle, else the ini crop
    std::vector<glassout::Fragment> fragments;  // from the welcome; panels messages lack them
    std::string active_profile_id;
    std::set<std::string> unknown_types_logged;
    std::string last_panel_list;
    SelectStatus last_select = SelectStatus::NotFound;
    bool not_found_warned = false;
    std::optional<glassout::EngineState> last_state;
    std::set<std::string> warned;  // one-time warnings already shown
    std::atomic<int64_t> last_frame_ms{-1};
    std::atomic<uint64_t> frames_in{0};

    // Main-thread state.
    std::optional<Frame565> current;
    uint64_t frames_sent = 0, bytes_sent = 0;
    int64_t last_send_duration_ms = 0;
    int64_t stats_at_ms = 0;
    uint64_t stats_frames_in = 0, stats_frames_sent = 0, stats_bytes = 0;

    Impl(Config c, std::unique_ptr<SimLink> s, Clock clk)
        : cfg(std::move(c)),
          sim(std::move(s)),
          clock(clk),
          esp(cfg.esp_host, cfg.esp_port, clk),
          policy(clk, cfg.min_send_interval_ms, cfg.full_refresh_s, cfg.diff_tolerance),
          active_crop(cfg.crop) {}

    void warn_once(const std::string& key, const std::string& text) {
        if (warned.insert(key).second) log::warn("%s", text.c_str());
    }

    // ---------------- GlassOut thread ----------------

    void on_connection(bool up) {
        std::lock_guard lock(mu);
        subscribed_id.clear();
        active_crop = cfg.crop;
        fragments.clear();
        active_profile_id.clear();
        last_panel_list.clear();
        last_select = SelectStatus::NotFound;
        not_found_warned = false;
        if (up) {
            log::info("GlassOut: connected to %s:%u", cfg.glassout_host.c_str(), cfg.glassout_port);
        } else {
            log::info("GlassOut: disconnected from the engine");
        }
    }

    void on_message(const glassout::Message& m) {
        std::lock_guard lock(mu);
        if (const auto* w = std::get_if<glassout::Welcome>(&m)) {
            if (w->state) on_state(*w->state);
            on_fragments(w->fragments, w->active_profile_id);
            on_panels(w->panels);
            on_candidates(w->candidates);
        } else if (const auto* s = std::get_if<glassout::StateMsg>(&m)) {
            on_state(s->state);
        } else if (const auto* p = std::get_if<glassout::PanelsMsg>(&m)) {
            on_panels(p->panels);
        } else if (const auto* c = std::get_if<glassout::CandidateMsg>(&m)) {
            on_candidates(c->rows);
        } else if (const auto* u = std::get_if<glassout::UnknownMsg>(&m)) {
            // Once per type at normal level: shows what newer engines send (e.g. config edits).
            if (unknown_types_logged.insert(u->type).second)
                log::info("GlassOut: ignoring '%s' messages", u->type.c_str());
        }
    }

    void on_state(const glassout::EngineState& s) {
        const glassout::EngineState prev = last_state.value_or(glassout::EngineState{});
        const bool first = !last_state.has_value();
        last_state = s;
        if (first || prev.is_admin != s.is_admin) {
            if (!s.is_admin)
                log::warn("GlassOut engine is not running as administrator: panel capture is "
                          "disabled. Restart GlassOut as administrator.");
        }
        if (first || prev.msfs_connection != s.msfs_connection)
            log::info("GlassOut: MSFS %s%s%s",
                      s.msfs_connection.empty() ? "state unknown" : s.msfs_connection.c_str(),
                      s.aircraft.empty() ? "" : ", aircraft: ", s.aircraft.c_str());
        if ((first || prev.marker_status != s.marker_status) && s.marker_status == "pending")
            log::warn("GlassOut cannot find its MSFS add-on yet: check it is in the Community "
                      "folder and that a flight is loaded.");
        if (s.directx_supported == false)
            warn_once("dx", "GlassOut reports DirectX " + s.directx_version.value_or("?") +
                                ": panel capture needs DirectX 12.");
        for (const auto& w : s.addon_warnings) warn_once("addon:" + w, "GlassOut: " + w);
    }

    void on_fragments(std::vector<glassout::Fragment> list, std::string active_profile) {
        fragments = std::move(list);
        active_profile_id = std::move(active_profile);
        if (fragments.empty()) return;
        std::string text;
        for (const auto& f : fragments)
            text += "  name=\"" + f.name + "\"  panel=" + f.panel_id +
                    "  x=" + std::to_string(f.x) + " y=" + std::to_string(f.y) + "  " +
                    std::to_string(f.width) + "x" +
                    std::to_string(f.height) +
                    (f.profile_id == active_profile_id ? "  (active profile)" : "") + "\n";
        log::info("GlassOut fragments (%zu):\n%s", fragments.size(), text.c_str());
    }

    void on_panels(const std::vector<glassout::Panel>& panels) {
        std::string list;
        for (const auto& p : panels)
            list += "  id=" + p.id + "  name=\"" + p.name + "\"  " + std::to_string(p.width) + "x" +
                    std::to_string(p.height) + (p.gpu_matched ? "" : "  (not rendered yet)") + "\n";
        if (list != last_panel_list) {
            last_panel_list = list;
            log::info("GlassOut panels (%zu):\n%s", panels.size(), list.empty() ? "  (none)\n" : list.c_str());
        }

        // A fragment of that name wins: it names both the panel and the rectangle to show.
        const glassout::Fragment* frag = find_fragment(fragments, cfg.panel, active_profile_id);
        const std::string_view wanted = frag ? std::string_view(frag->panel_id) : cfg.panel;
        const Selection sel = select_panel(panels, wanted);
        if (frag && cfg.crop)
            warn_once("fragment-crop", "using the crop of GlassOut fragment '" + frag->name +
                                           "'; the [image] crop setting is ignored");
        active_crop = cfg.crop;
        if (frag) active_crop = Crop{frag->x, frag->y, frag->width, frag->height};
        if (sel.status != SelectStatus::Selected && !subscribed_id.empty()) {
            // The panel went away (e.g. aircraft or flight reload). Forget the subscription so
            // it is renewed when the panel comes back, even under the same id.
            log::info("panel %s is no longer available", subscribed_id.c_str());
            subscribed_id.clear();
        }
        if (sel.status == SelectStatus::NotFound) {
            if (!not_found_warned) {
                if (frag)
                    log::warn("fragment '%s' uses panel '%s', which GlassOut does not offer "
                              "right now", frag->name.c_str(), frag->panel_id.c_str());
                else
                    log::warn("panel '%s' not found among GlassOut panels or fragments; set "
                              "[glassout] panel to one of the names listed above",
                              cfg.panel.c_str());
            }
            not_found_warned = true;
        } else if (sel.status == SelectStatus::NotMatchedYet) {
            if (last_select != SelectStatus::NotMatchedYet)
                log::info("panel %s found, waiting for it to be rendered", sel.panel->id.c_str());
        } else if (subscribed_id != sel.panel->id) {
            if (!subscribed_id.empty() && glassout)
                glassout->send_text(glassout::make_unsubscribe(subscribed_id));
            if (glassout && glassout->send_text(glassout::make_subscribe(sel.panel->id, cfg.target_fps))) {
                subscribed_id = sel.panel->id;
                log::info("subscribed to panel %s (%dx%d) at %d fps", sel.panel->id.c_str(),
                          sel.panel->width, sel.panel->height, cfg.target_fps);
                if (frag)
                    log::info("showing fragment '%s': x=%d y=%d %dx%d", frag->name.c_str(),
                              frag->x, frag->y, frag->width, frag->height);
                if (cfg.candidate_pick > 0)
                    glassout->send_text(glassout::make_candidate_pick(subscribed_id, cfg.candidate_pick));
            }
        }
        if (sel.status != SelectStatus::NotFound) not_found_warned = false;
        last_select = sel.status;
    }

    void on_candidates(const std::vector<glassout::CandidateRow>& rows) {
        for (const auto& r : rows)
            if (r.panel_id == subscribed_id)
                log::info("panel %s has %d texture candidates, using pick %d (set candidate_pick "
                          "to change)", r.panel_id.c_str(), r.count, r.pick);
    }

    void on_frame(const glassout::Frame& f) {
        try {
            process_frame(f);
        } catch (const std::exception& e) {  // e.g. bad_alloc: drop the frame, keep running
            log::warn("GlassOut: dropped frame %u: %s", f.frame_number, e.what());
        }
    }

    void process_frame(const glassout::Frame& f) {
        std::optional<Crop> crop;
        {
            std::lock_guard lock(mu);
            if (f.panel_id != subscribed_id) return;
            crop = active_crop;
        }
        const auto img = jpeg::decode(f.jpeg);
        if (!img) {
            log::verbose("GlassOut: could not decode frame %u", f.frame_number);
            return;
        }
        if (crop) {
            if (const auto err = validate_crop(*crop, img->w, img->h)) {
                std::lock_guard lock(mu);
                warn_once("crop", *err + " - ignoring crop");
                crop.reset();
            }
        }
        frames.put(render_to_display(*img, crop));
        last_frame_ms = clock();
        ++frames_in;
    }

    // ---------------- main thread ----------------

    void update_display_connection() {
        const int64_t last = last_frame_ms.load();
        const bool streaming =
            last >= 0 && clock() - last < static_cast<int64_t>(cfg.esp_idle_release_s) * 1000;
        if (streaming && !esp.connected()) {
            if (esp.try_connect()) {
                log::info("display: connected to %s:%u", cfg.esp_host.c_str(), cfg.esp_port);
                policy.on_connected();
            }
        } else if (!streaming && esp.connected()) {
            log::info("display: no DCDU frames for %d s, releasing the display", cfg.esp_idle_release_s);
            esp.disconnect();
        }
    }

    void send_if_due() {
        if (!esp.connected()) return;
        if (current && policy.should_send(*current)) {
            const int64_t t0 = clock();
            bool ok = false;
            size_t bytes = 0;
            if (cfg.encoding == Encoding::Jpeg) {
                const auto enc = jpeg::encode(frame565_to_rgb(*current), cfg.jpeg_quality);
                if (!enc.empty() && enc.size() <= jpeg::kEspMaxJpegBytes) {
                    ok = esp.send_image(wire::Type::Jpeg, kOutW, kOutH, enc);
                    bytes = enc.size();
                } else {
                    std::lock_guard lock(mu);
                    warn_once("jpegsize", enc.empty()
                                              ? "JPEG encoding failed; sending raw frames instead"
                                              : "JPEG frame too large for the display (max 64 KiB); "
                                                "sending raw frames instead when that happens");
                }
            }
            if (!bytes) {
                const auto raw = frame565_bytes(*current);
                ok = esp.send_image(wire::Type::Raw565, kOutW, kOutH, raw);
                bytes = raw.size();
            }
            if (ok) {
                policy.mark_sent(*current);
                ++frames_sent;
                bytes_sent += bytes + wire::kHeaderSize;
                last_send_duration_ms = clock() - t0;
            }
        }
        if (esp.connected() && policy.heartbeat_due() && esp.send_heartbeat()) policy.mark_any_tx();
    }

    void handle_buttons() {
        for (const ButtonEvent& e : esp.poll_buttons(0)) {
            const DispatchResult r = dispatch_button(*sim, cfg, e);
            log::info("button %u %s%s%s: %s", e.id, e.pressed ? "pressed" : "released",
                      r.lvar.empty() ? "" : " -> L:", r.lvar.c_str(), outcome_text(r.outcome));
        }
    }

    void log_stats() {
        const int64_t now = clock();
        if (now - stats_at_ms < kStatsIntervalMs) return;
        const double secs = (now - stats_at_ms) / 1000.0;
        const uint64_t in = frames_in.load();
        if (in != stats_frames_in || frames_sent != stats_frames_sent)
            log::info("stats: %.1f frames/s in, %llu sent, %.1f KB/s to display, last send %lld ms",
                      (in - stats_frames_in) / secs,
                      static_cast<unsigned long long>(frames_sent - stats_frames_sent),
                      (bytes_sent - stats_bytes) / 1024.0 / secs,
                      static_cast<long long>(last_send_duration_ms));
        stats_at_ms = now;
        stats_frames_in = in;
        stats_frames_sent = frames_sent;
        stats_bytes = bytes_sent;
    }
};

App::App(Config cfg, std::unique_ptr<SimLink> sim, Clock clock)
    : impl_(std::make_unique<Impl>(std::move(cfg), std::move(sim), std::move(clock))) {}

App::~App() = default;

int App::run(const std::atomic<bool>& stop) {
    Impl& s = *impl_;
    s.stats_at_ms = s.clock();
    s.glassout = std::make_unique<GlassOutClient>(
        s.cfg, GlassOutEvents{
                   [&s](const glassout::Message& m) { s.on_message(m); },
                   [&s](const glassout::Frame& f) { s.on_frame(f); },
                   [&s](bool up) { s.on_connection(up); },
                   [](const std::string& e) { log::verbose("GlassOut: bad message: %s", e.c_str()); },
               });
    s.glassout->start();

    while (!stop) {
        s.sim->poll();
        if (s.frames.wait_for(std::chrono::milliseconds(kLoopWaitMs)))
            if (auto f = s.frames.take()) s.current = std::move(*f);
        s.update_display_connection();
        s.send_if_due();
        s.handle_buttons();
        s.log_stats();
    }

    s.glassout->stop();
    s.esp.disconnect();
    return 0;
}

}  // namespace dcdu
