# msfs-dcdu bridge Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A Windows console app that streams the GlassOut DCDU panel to the JC3248W535C over
the XTE-DCDU TCP protocol and turns its 8 button events into Fenix A320 L:var writes.

**Architecture:** Pure core library (`dcdu_core`: wire, config, GlassOut parsing, image,
diff, send policy) unit-tested with doctest; thin I/O shell (WinHTTP WebSocket, Winsock,
libjpeg-turbo, SimConnect) wired together in `App`. SimConnect is an optional backend so CI
(which has no MSFS SDK) builds and tests everything else.

**Tech Stack:** C++20, CMake ≥ 3.24, MSVC (VS 2026), WinHTTP, Winsock2, libjpeg-turbo 3.0.4
(ExternalProject), nlohmann/json 3.11.3 and doctest 2.4.11 (FetchContent, pinned URL+SHA256),
MSFS 2024 SimConnect SDK (optional at build time), GitHub Actions `windows-latest`.

**Spec:** `docs/specs/2026-12-05-msfs-dcdu-bridge-design.md`

## Global Constraints

- Windows x64 only; GPL-3.0-or-later; no personal names/emails in repo content.
- Wire: 18-byte LE header, magic `0x55444344`, version `0x01`; types 0x01 JPEG, 0x02 heartbeat,
  0x03 button (ESP→bridge, width=id 0–7, height=state), 0x04 raw RGB565 LE (`w*h*2` bytes).
- Output frame is exactly 480×320. Heartbeat every 2000 ms when idle (ESP timeout 5000 ms).
- Defaults: glassout `127.0.0.1:8787`, `app_key=demo`, `connection_type=viewer`,
  `target_fps=10`, `candidate_pick=0`; esp port 4711; `encoding=raw`, `jpeg_quality=85`,
  `diff_tolerance=24`, `min_send_interval_ms=250`, `full_refresh_s=30`,
  `esp_idle_release_s=30`.
- No new dependencies beyond those listed in Tech Stack.
- No `sleep` in tests; time is injected (`Clock` = `std::function<int64_t()>` ms).

## Review Focus

1. GlassOut engine restarts or panel list changes mid-stream → bridge re-selects and
   resubscribes without restart (Task 7 test `reconnects_and_resubscribes`).
2. Configured panel not found / never `gpuMatched` → clear periodic log naming available
   panels, no subscribe (Task 3 `select_panel_*` + Task 9 status test).
3. ESP unreachable or occupied by the X-Plane plugin → backoff, no busy loop, frames dropped
   not queued (Task 6 `dial_failure_backs_off`, Task 5 mailbox drops old frames).
4. Odd panel sizes (tiny, huge, non-4:3, crop outside panel) → valid 480×320 letterboxed
   output, config error for crop outside panel (Task 4 tests).
5. Malformed input from the network (truncated frames, bad JSON, wrong magic from ESP) →
   logged and dropped/disconnected, never a crash (Tasks 1, 3, 6).

---

### Task 1: Scaffold, CI, wire protocol

**Files:** `CMakeLists.txt`, `cmake/deps.cmake`, `.gitignore`, `.gitattributes`, `LICENSE`
(GPL-3.0 text), `README.md` (stub), `.github/workflows/ci.yml`, `src/core/wire.hpp/.cpp`,
`tests/test_main.cpp`, `tests/test_wire.cpp`.

**Produces:**
```cpp
namespace dcdu::wire {
constexpr uint32_t kMagic = 0x55444344; constexpr uint8_t kVersion = 1;
enum class Type : uint8_t { Jpeg = 1, Heartbeat = 2, Button = 3, Raw565 = 4 };
constexpr size_t kHeaderSize = 18;
struct Header { Type type; uint32_t seq; uint16_t width, height; uint32_t payload_len; };
std::array<uint8_t, kHeaderSize> pack(const Header&);
enum class ParseError { BadMagic, BadVersion };
std::variant<Header, ParseError> parse(const uint8_t* p /*18 bytes*/);
}
```
- [ ] Tests: `pack` of a heartbeat seq=7 equals bytes `44 43 44 55 01 02 07 00 00 00 00 00 00 00 00 00 00 00`;
  pack→parse round-trip for Raw565 480×320 len 307200; parse returns `BadMagic` / `BadVersion`.
- [ ] Run (fails), implement, run (passes): `cmake --preset default && cmake --build build --config Release && ctest --test-dir build -C Release`.
- [ ] CI: `windows-latest`, configure + build + ctest, on push/PR. Commit `feat(wire): ...` and `build: ...`.

### Task 2: Config + button map

**Files:** `src/core/config.hpp/.cpp`, `tests/test_config.cpp`, `msfs-dcdu.ini.example`.

**Produces:**
```cpp
namespace dcdu {
enum class ConnectionType { Viewer, Process }; enum class Encoding { Raw, Jpeg };
struct Crop { int x, y, w, h; };
struct ButtonMap { std::string lvar; double value_press = 1, value_release = 0; bool send_release = true; };
struct Config {
  std::string glassout_host = "127.0.0.1"; uint16_t glassout_port = 8787;
  std::string app_key = "demo"; ConnectionType connection_type = ConnectionType::Viewer;
  std::string panel; int candidate_pick = 0; int target_fps = 10;
  std::string esp_host; uint16_t esp_port = 4711;
  Encoding encoding = Encoding::Raw; int jpeg_quality = 85; std::optional<Crop> crop;
  int diff_tolerance = 24; int min_send_interval_ms = 250; int full_refresh_s = 30;
  int esp_idle_release_s = 30; std::string log_level = "normal"; std::string log_file;
  std::array<std::optional<ButtonMap>, 8> buttons;
};
struct ConfigError { int line; std::string message; };
std::variant<Config, std::vector<ConfigError>> parse_config(std::string_view text);
}
```
- [ ] Tests: example file parses with spec defaults; comments `;`/`#` and inline `;` comments
  stripped; keys case-insensitive; missing `panel` or `esp.host` → error naming the key;
  `target_fps` outside 10–120, `jpeg_quality` outside 1–100, bad `crop` (not 4 ints, w/h ≤ 0),
  `[button.8]`, unknown `connection_type` → errors with line numbers; unknown keys → no error.
- [ ] Example ini contains the §4.4 default Fenix mapping with source comment. Commit.

### Task 3: GlassOut frame + messages + panel selection

**Files:** `src/core/glassout_protocol.hpp/.cpp`, `src/core/panel_select.hpp/.cpp`, tests.

**Produces:**
```cpp
namespace dcdu::glassout {
struct Frame { std::string panel_id; uint32_t frame_number; uint16_t width, height;
               uint64_t engine_ts_ms; std::span<const uint8_t> jpeg; };
std::optional<Frame> parse_frame(std::span<const uint8_t>);  // nullopt if truncated / no JPEG
struct Panel { std::string id, name; int width, height; bool gpu_matched; };
struct EngineState { bool is_admin, msfs_detected, is_in_flight; std::string msfs_connection,
  encoder, aircraft, marker_status; std::optional<std::string> directx_version;
  std::optional<bool> directx_supported; std::vector<std::string> addon_warnings_text; };
struct CandidateRow { std::string panel_id; int count, pick; };
using Message = std::variant<struct Welcome, struct StateMsg, struct PanelsMsg,
  struct CandidateMsg, struct HeartbeatMsg, struct UnknownMsg>;
// Welcome{client_id, state, panels, candidates}; StateMsg{state}; PanelsMsg{panels};
// CandidateMsg{rows}; UnknownMsg{type}
std::variant<Message, std::string /*error*/> parse_message(std::string_view json);
std::string make_subscribe(std::string_view panel_id, int fps);
std::string make_unsubscribe(std::string_view panel_id);
std::string make_candidate_pick(std::string_view panel_id, int pick);
std::string strip_html(std::string_view);   // addonWarnings html → plain text
}
namespace dcdu {
enum class SelectStatus { Selected, NotMatchedYet, NotFound };
struct Selection { SelectStatus status; const glassout::Panel* panel; };
Selection select_panel(const std::vector<glassout::Panel>&, std::string_view wanted);
// exact id match first, else first case-insensitive substring match on name
}
```
- [ ] Tests: frame bytes built per layout parse (idLen 0 and 255, JPEG offset `1+N+16`);
  truncated header / zero-length JPEG → nullopt; welcome with and without optional fields;
  state with `addonWarnings` → tags stripped; invalid JSON / missing `type` → error string;
  unknown `type` → UnknownMsg; `make_subscribe("DCDU",10)` == `{"type":"subscribe.panel","panelId":"DCDU","targetFps":10,"debug":false}`;
  select by id, by name ignoring case, not matched, not found, id beats name.
- [ ] Commit.

### Task 4: Image pipeline + JPEG codec

**Files:** `src/core/image.hpp/.cpp`, `src/io/jpeg_codec.hpp/.cpp`, tests, `tests/fixtures/`.

**Produces:**
```cpp
namespace dcdu {
constexpr int kOutW = 480, kOutH = 320;
struct Rgb888 { int w, h; std::vector<uint8_t> px; };          // tightly packed RGB
using Frame565 = std::vector<uint16_t>;                         // kOutW*kOutH, LE on the wire
std::optional<std::string> validate_crop(const Crop&, int src_w, int src_h); // error text
Frame565 render_to_display(const Rgb888& src, std::optional<Crop> crop);
uint16_t to_rgb565(uint8_t r, uint8_t g, uint8_t b);
std::vector<uint8_t> frame565_bytes(const Frame565&);           // little-endian bytes
}
namespace dcdu::jpeg {
std::optional<Rgb888> decode(std::span<const uint8_t>);
std::vector<uint8_t> encode_565(const Frame565&, int quality);  // for Encoding::Jpeg
}
```
Algorithm: aspect-fit scale = min(480/cw, 320/ch); dest rect centred, rest black.
Downscale (scale < 1): area average — each dest pixel averages the source pixels whose
area overlaps it (fractional edge weights). Upscale: bilinear.
- [ ] Tests: solid colour image any size → all inside pixels that colour, letterbox 0;
  960×640 checkerboard of 2×2 blocks → uniform mid-grey (area average, not nearest);
  1000×200 → content rows 112..207, rest black; crop selects sub-rect; crop outside panel →
  validate error; to_rgb565(255,255,255)=0xFFFF, (255,0,0)=0xF800; bytes LE;
  jpeg round-trip of a fixture decodes to the right size; corrupt JPEG → nullopt.
- [ ] Commit.

### Task 5: Change detection, send policy, mailbox

**Files:** `src/core/change_detect.hpp/.cpp`, `src/core/send_policy.hpp/.cpp`,
`src/core/mailbox.hpp`, tests.

**Produces:**
```cpp
namespace dcdu {
int changed_tiles(const Frame565& a, const Frame565& b, int tolerance /*0-255 per channel*/);
// 32x32 tiles (480x320 → 15x10); pixel changed if any channel (expanded to 8 bit) differs > tolerance
using Clock = std::function<int64_t()>;
class SendPolicy {
 public:
  SendPolicy(Clock, int min_interval_ms, int full_refresh_s, int tolerance);
  void on_connected();                         // next frame forced
  bool should_send(const Frame565& candidate); // true ⇒ caller sends it and calls mark_sent
  void mark_sent(const Frame565&);
  bool heartbeat_due() const; void mark_any_tx();   // heartbeat after 2000 ms of no tx
};
template <class T> class Mailbox { public: void put(T); std::optional<T> take(); // latest wins
  bool wait_for(std::chrono::milliseconds); };
}
```
- [ ] Tests (fake clock): identical → 0 tiles; one pixel delta 8 with tolerance 24 → 0, delta
  64 → 1; first frame after `on_connected` sends; unchanged frame not sent; changed frame
  inside 250 ms not sent, after → sent; unchanged frame after 30 s → sent; heartbeat due at
  2000 ms of silence and not at 1999; mailbox put a,b → take b then nullopt.
- [ ] Commit.

### Task 6: Logging + EspLink

**Files:** `src/io/log.hpp/.cpp`, `src/io/esp_link.hpp/.cpp`, `tests/fake_esp.hpp/.cpp`,
`tests/test_esp_link.cpp`.

**Produces:**
```cpp
namespace dcdu::log { enum class Level { Quiet, Normal, Verbose };
void init(Level, const std::string& file); void info(fmt...); void warn(...); void verbose(...); }
// printf-style: void info(const char* fmt, ...); timestamps, one line per event
namespace dcdu {
struct ButtonEvent { uint8_t id; bool pressed; };
class EspLink {  // owns a Winsock socket; all methods called from one thread
 public:
  EspLink(std::string host, uint16_t port, Clock);
  bool connected() const;
  bool try_connect();             // respects backoff 1 s → 30 s ×2; resolves IP or name
  void disconnect();
  bool send_frame(const Frame565&, wire::Type type, std::span<const uint8_t> payload);
  bool send_heartbeat();
  std::vector<ButtonEvent> poll_buttons();   // non-blocking; bad magic ⇒ disconnect
};
}
```
- [ ] Fake ESP: Winsock listener on 127.0.0.1:0, accepts one client, parses headers per
  contract (closes on wrong length like the firmware), records frames, can send button events.
- [ ] Tests: frame arrives with seq increasing and 307200-byte payload; heartbeat recorded;
  button event 3 pressed → `poll_buttons` returns {3,true}; fake sends bad magic → link
  disconnects; connecting to a closed port fails and second `try_connect` before backoff
  returns false without dialling.
- [ ] Commit.

### Task 7: GlassOutClient (WinHTTP WebSocket)

**Files:** `src/io/glassout_client.hpp/.cpp`, `tests/fake_glassout.hpp/.cpp` (minimal WS
server: HTTP upgrade with SHA-1 via BCrypt, unmasked server frames, masked client frames,
text+binary), `tests/test_glassout_client.cpp`.

**Produces:**
```cpp
namespace dcdu {
struct GlassOutEvents {
  std::function<void(const glassout::Message&)> on_message;
  std::function<void(glassout::Frame)> on_frame;   // jpeg span valid only during call
  std::function<void(bool connected)> on_connection;
};
class GlassOutClient {
 public:
  GlassOutClient(const Config&, GlassOutEvents);
  void start(); void stop();                       // own receive thread, reconnect 100 ms → 5 s
  void send_text(const std::string&);              // thread-safe
};
}
```
URL path `/ws?name=msfs-dcdu-bridge&appKey=<url-encoded>&connectionType=viewer|process`.
- [ ] Tests: connects, receives welcome → on_message Welcome; binary frame → on_frame with
  panel id; `send_text(make_subscribe)` received by fake; fake closes → on_connection(false)
  then reconnect → on_connection(true) (`reconnects_and_resubscribes` is in Task 9).
- [ ] Commit.

### Task 8: SimLink

**Files:** `src/io/sim_link.hpp`, `src/io/sim_link_null.cpp`, `src/io/sim_link_simconnect.cpp`
(compiled only when `MSFS_SDK` found: CMake var `MSFS_SDK`, default `$ENV{MSFS2024_SDK}`),
`tests/test_button_dispatch.cpp`.

**Produces:**
```cpp
namespace dcdu {
class SimLink { public: virtual ~SimLink() = default;
  virtual void poll() = 0;                         // connect/reconnect every 5 s, dispatch msgs
  virtual bool connected() const = 0;
  virtual bool set_lvar(const std::string& name, double value) = 0; };
std::unique_ptr<SimLink> make_sim_link();          // SimConnect if built in, else null (logs)
void dispatch_button(SimLink&, const Config&, ButtonEvent);  // press → value_press; release →
                                                   // value_release if send_release; unmapped → log
}
```
SimConnect impl: `SimConnect_Open("msfs-dcdu-bridge")`; per L:var one data definition
`AddToDataDefinition(def, "L:<name>", "number", SIMCONNECT_DATATYPE_FLOAT64)`, created lazily
and recreated after reconnect; `SetDataOnSimObject(def, SIMCONNECT_OBJECT_ID_USER, 0, 0, 8, &v)`;
`SIMCONNECT_RECV_ID_QUIT` / errors ⇒ close and retry.
- [ ] Tests with a recording fake SimLink: press of mapped button → one write `S_DCDU1_LSK1R`=1;
  release → =0; `send_release=false` → no write on release; unmapped button → no write;
  disconnected sim → write skipped (returns false, logged).
- [ ] Manual (user, in sim): each button acts in the Fenix. Commit.

### Task 9: App orchestration + main

**Files:** `src/app/app.hpp/.cpp`, `src/app/main.cpp`, `tests/test_app.cpp`.

**Produces:** `class App { public: App(Config, std::unique_ptr<SimLink>, Clock); int run(std::atomic<bool>& stop); };`
`main`: load `msfs-dcdu.ini` beside the exe (or path arg), print config errors and exit 2,
Ctrl-C handler sets stop.

Behaviour: on Welcome/Panels → log every panel (`id name WxH gpuMatched`), `select_panel`,
subscribe when Selected and not yet subscribed (unsubscribe old id if it changed), send
candidate pick if `candidate_pick > 0`; on State → log changes in `isAdmin`, `msfsConnection`,
`marker_status` with hints (not admin ⇒ "run GlassOut as administrator"; marker pending ⇒
"install GlassOut add-on in Community folder / load into flight"); frames for the selected
panel → decode → render → mailbox; ESP thread: connect only while frames arrived within
`esp_idle_release_s`, apply SendPolicy, send raw (0x04, 480×320) or JPEG (0x01), heartbeats,
poll buttons → dispatch; stats line every 10 s: frames in, frames sent, bytes/s, last send ms.
- [ ] Tests (fake GlassOut + fake ESP + recording SimLink): frames for the configured panel
  reach the fake ESP as 480×320 raw; identical second frame not resent;
  `reconnects_and_resubscribes`: fake GlassOut drops and accepts again → new subscribe seen and
  frames resume; panel not gpuMatched → no subscribe until a `panels` update flips it; no frames
  for `esp_idle_release_s` → ESP disconnected; button event from fake ESP → recorded L:var write.
- [ ] Commit.

### Task 10: Docs, release workflow, publish

**Files:** `README.md`, `.github/workflows/release.yml` (tag `v*` → build zip with exe + example
ini; SimConnect build is local-only because the SDK is not in CI, so release zips built by CI
contain the null backend — document building with the SDK locally), `CHANGELOG.md`.
- [ ] README: what it is, requirements (GlassOut running elevated, add-on, MSFS 2024 SDK for
  buttons), config reference, finding the panel id from the log, button mapping table with
  source, wire contract pointer to plugin-xte-dcdu, build & test commands.
- [ ] Create public GitHub repo `msfs-dcdu`, push, confirm CI green.

---

## Deviations made during implementation

- C++20 (for `std::span`), not C++17.
- `jpeg_codec` and the button dispatch live in `dcdu_core` (no OS calls); `dispatch_button`
  returns a `DispatchResult` and the app logs it, so core does not depend on logging.
- `EspLink::send_image(type, w, h, payload)` replaces `send_frame(...)`;
  `poll_buttons(int wait_ms = 0)` can wait, which keeps the tests free of sleeps.
- `ButtonEvent` is declared in `core/sim_link.hpp`.
- SimConnect is linked dynamically (`SimConnect.dll` copied next to the exe).
- JPEG frames larger than the firmware's 64 KiB buffer fall back to raw.
