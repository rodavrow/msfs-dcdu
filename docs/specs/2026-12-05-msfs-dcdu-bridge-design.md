# msfs-dcdu bridge — design

Status: design, awaiting user approval. Supersedes the earlier "Option A brief" version of
this file. Firmware work is out of scope here (done separately in plugin-xte-dcdu).

## 1. Intent

Show the live Fenix A320 DCDU from MSFS 2024 on the user's Guition JC3248W535C
(ESP32-S3, 480×320 landscape) over Wi-Fi only, and make its 8 physical buttons operate the
Fenix DCDU. This repeats the user's X-Plane XTE-DCDU setup on MSFS: the ESP firmware is
reused, and this repo provides the PC-side **bridge** that replaces the X-Plane plugin.

Goals
- Sharp, legible DCDU on the board; updates within ~0.5 s of a change in the sim.
- 8 buttons → Fenix DCDU controls, mapping in a config file.
- Survives restarts in any order (sim, GlassOut, bridge, ESP) without manual action.
- Clear status: why nothing is showing (engine not admin, no add-on, panel not found, ESP
  unreachable, SimConnect down).

Non-goals (v1)
- Touchscreen input (possible later via GlassOut `panel.input`).
- Dirty-rect / compressed transport (`0x05`); decide later from logged throughput.
- GlassOut licence handling — the user's licensed GlassOut app removes DEMO for all clients.
- Installer, tray UI, auto-start. Plain console exe + config file.

Anti-goals
- Hard-coding the panel id or L:var names in code.
- Any change to the ESP wire protocol (the X-Plane plugin must keep working).

## 2. Decisions already made (user, 2026-12-05, relayed via the plugin-xte-dcdu session)

1. Aircraft/sim: Fenix A320, MSFS 2024.
2. User has a GlassOut licence.
3. DCDU panel id: configurable; user fills it in.
4. Separate app in this repo; nothing shared in code with plugin-xte-dcdu (GPL-3.0-or-later;
   used for reference only — this repo will also be GPL-3.0-or-later so borrowing is fine).
5. Approved dependencies: MSFS 2024 SimConnect SDK, WinHTTP WebSocket, libjpeg-turbo.

## 3. Approaches considered

- **A (chosen): PC bridge.** GlassOut → bridge (decode/scale/diff) → ESP over the existing TCP
  protocol; buttons back through the same socket → SimConnect. ESP stays a dumb blitter.
- B: MobiFlight for buttons — USB-serial only and needs its own firmware on the board. Rejected.
- C: ESP talks to GlassOut directly — still needs a PC process for buttons, and the ESP would
  decode full-size JPEGs with no server-side scaling. Rejected.

## 4. Architecture

```
GlassOut engine :8787 ──WS (JSON + binary JPEG)──> GlassOutClient
                                                       │ PanelFrame
                                                       ▼
                       FramePipeline: decode → crop → box-scale fit 480×320 → RGB565 LE
                                      → tile diff (tolerance) → "changed?"
                                                       │ full frame 0x04
                                                       ▼
                       EspLink (Winsock TCP client → esp32_host:4711)
                         heartbeat 0x02 every 2 s idle · reads 0x03 button events
                                                       │ ButtonEvent
                                                       ▼
                       SimLink (SimConnect) → L:var writes per [button.N]
```

One process, C++20, CMake, MSVC (VS 2026 Community is installed), Windows x64 only.
Threads: GlassOut WS receive thread, ESP link thread, SimConnect thread; frames handed to the
ESP thread through a single-slot "latest frame" mailbox (older pending frames are dropped).

### 4.1 Modules (pure core, I/O shell)

Pure, unit-tested:
- `wire` — pack/parse the 18-byte header (contract in §5).
- `glassout_frame` — parse binary frame: `u8 idLen`, panelId, `u32 frameNumber`,
  `u16 w`, `u16 h`, `u64 engineTimestampMs`, JPEG at `1+idLen+16`. Bounds-checked.
- `glassout_messages` — build/parse JSON messages (welcome, state, panels, candidateInfo,
  heartbeat; subscribe.panel, set.candidatePick).
- `panel_select` — choose panel by exact id or case-insensitive name substring; require
  `gpuMatched`.
- `image` — RGB888 → crop → area-average scale with aspect fit + black letterbox → RGB565 LE.
- `change_detect` — 32×32 tiles, per-channel tolerance, returns changed-tile count.
- `config` — INI parse + validation with actionable errors.
- `send_policy` — decides when to send: changed && interval elapsed, forced full frame on
  ESP (re)connect and every `full_refresh_s`.

I/O shell:
- `GlassOutClient` — WinHTTP WebSocket; URL
  `ws://host:port/ws?name=msfs-dcdu-bridge&appKey=<cfg>&connectionType=<cfg>`; reconnect with
  backoff (100 ms → 5 s); resubscribe on reconnect; `targetFps` = 10.
- `JpegDecoder` — libjpeg-turbo `tj3Decompress8` to RGB.
- `EspLink` — Winsock; dial with backoff; resolve IP or `.local` name.
- `SimLink` — SimConnect open/reconnect, L:var data definitions, `SetDataOnSimObject`.
- `main` — wiring, Ctrl-C shutdown, status line, stats.

### 4.2 GlassOut specifics (from the developer docs, re-read before coding)

Docs: https://glassout.flyingart.dev/library/developers/ — `architecture`, `sdk`, `http-api`,
`websocket-protocol`, `engine-state`. Message shapes needed for v1 (per those pages):
- Server→client text JSON, all with `type`:
  `welcome {clientId, state, panels, configs, licenseOwners?, candidateInfo?, devices?,
  activeProfileId?, activeLayoutId?}` (`?` = only on newer engines; absent must be tolerated),
  `state {state}`, `panels {panels}`, `heartbeat {}` (~10 s), `candidateInfo {rows}` with rows
  `{panelId, candidateCount, pick}`. Unknown types are ignored (logged at verbose).
- Panel: `{id, name, width, height, gpuMatched}`. EngineState fields as listed below.
- Client→server: `{"type":"subscribe.panel","panelId":…,"targetFps":10,"debug":false}`,
  `{"type":"unsubscribe.panel","panelId":…}`, `{"type":"set.candidatePick","panelId":…,"pick":n}`.
- `GET /status` startup diagnostic: not implemented in v1 (the WebSocket `welcome` already
  carries the same state and panel list, which the bridge logs).
- No live engine is available during development, so unit/integration fixtures are
  hand-built JSON plus JPEGs encoded from a synthetic DCDU-like test image; a capture of real
  frames from the user's sim is added later as an extra golden fixture.

- `connectionType` default `viewer` (does not keep the engine alive; assumes the user's
  GlassOut app owns it). Configurable to `process`. Log clearly when the engine goes away.
- Log EngineState from `welcome`/`state`: `isAdmin` (false ⇒ capture disabled),
  `msfsConnection`, `directX`, `markerInjection.status` (`pending` ⇒ GlassOut add-on missing
  from Community folder or not in flight), `aircraft`, `addonWarnings` (text only, never
  render HTML).
- On `welcome`/`panels`: log every panel (id, name, w×h, gpuMatched) so the user can pick.
  Subscribe only once the selected panel is `gpuMatched`.
- `candidateInfo`: log; `candidate_pick` config sends `set.candidatePick` after subscribing.
- `appKey`: configurable, default `demo` (docs: "analytics and future billing"; no
  validation documented). Ask the GlassOut author before any public release.
- Engine skips identical frames but forces one ~1/s; the bridge's own diff stops resends.
- Read the socket promptly: the engine's quality ladder drops quality when our buffer backs up.

### 4.3 Image + send policy

- Optional source crop `[crop] x,y,w,h` in panel pixels (for texture margins).
- Area-average downscale (box filter) to fit 480×320, letterbox black. Upscale (if the panel
  is smaller) uses bilinear.
- RGB565 little-endian (what the firmware's Arduino_GFX canvas expects).
- Tile diff tolerance absorbs JPEG noise / quality-ladder steps (default: any channel delta
  > 24 of 255 in a pixel marks the tile changed; configurable).
- Defaults: `min_send_interval_ms = 250`, `full_refresh_s = 30`, heartbeat 2000 ms when idle.
- ESP connection policy (builder-check answer, my call): the bridge connects to the ESP only
  while it has the selected panel subscribed and frames are arriving, and releases the
  connection after `esp_idle_release_s` (default 30) with no GlassOut frames, so the
  X-Plane plugin can use the board when MSFS isn't running. Buttons pressed with no
  connection are lost (nothing to operate anyway).
- Encoding (my call): `encoding = raw` (type 0x04, lossless, default) or `jpeg` (type 0x01,
  `jpeg_quality`, re-encoded at 480×320 with libjpeg-turbo — firmware already decodes it).
  Raw is the default because text sharpness is the goal and TJpgDec decode on the ESP costs
  time; the jpeg option exists so the stats can decide with real numbers.
- Full frame 0x04 = 307 200 bytes (~150–300 ms on ESP32-S3 Wi-Fi). Stats line every 10 s:
  frames in/out, bytes/s out, last send duration. This decides whether `0x05` is worth it.

### 4.4 Buttons (Fenix A320, MSFS 2024)

Mechanism: SimConnect `AddToDataDefinition("L:<name>", "number")` +
`SetDataOnSimObject(SIMCONNECT_OBJECT_ID_USER)`. Community-reported to work for global
L:vars since MSFS 2020 SU12 and in 2024; **to be verified on the user's sim** in the first
implementation task (manual test: press → L:var changes → Fenix DCDU reacts). Fallback if
writes are ignored: Fenix may need press=1/release=0 pulses or a calculator-code path via a
WASM helper — would be raised with the user, not added silently.

Fenix L:var names, source: YourControls Fenix A320 config
(github.com/D1ngtalk/Yourcontrols-config-for-Fenixsim-A320, "DCDU1" section):
`S_DCDU1_PGUP`, `S_DCDU1_PGDN`, `S_DCDU1_MSGUP`, `S_DCDU1_MSGDWN`, `S_DCDU1_LSK1L`,
`S_DCDU1_LSK2L`, `S_DCDU1_LSK1R`, `S_DCDU1_LSK2R` (also `PRINT`, `DIM`, `BRT`).

Default mapping, mirroring the X-Plane config's button order:

| btn | GPIO | X-Plane command      | Fenix L:var (default)       |
|-----|------|----------------------|-----------------------------|
| 0   | IO5  | CPDLC1/PageMinus     | L:S_DCDU1_PGUP  (verify)    |
| 1   | IO6  | CPDLC1/PagePlus      | L:S_DCDU1_PGDN  (verify)    |
| 2   | IO7  | CPDLC1/LSK1R         | L:S_DCDU1_LSK1R             |
| 3   | IO15 | CPDLC1/LSK2R         | L:S_DCDU1_LSK2R             |
| 4   | IO16 | CPDLC1/LSK2L         | L:S_DCDU1_LSK2L             |
| 5   | IO46 | CPDLC1/LSK1L         | L:S_DCDU1_LSK1L             |
| 6   | IO9  | CPDLC1/MessagePlus   | L:S_DCDU1_MSGDWN (verify)   |
| 7   | IO14 | CPDLC1/MessageMinus  | L:S_DCDU1_MSGUP  (verify)   |

"verify" = direction (PGE−/PGE+, MSG−/MSG+) to be confirmed in the sim.
Config per button: `lvar`, `value_press` (1), `value_release` (0), `send_release` (true).
Release events are written so momentary Fenix buttons don't stick. SimConnect reconnects
when the sim restarts; button presses while disconnected are logged and dropped.

## 5. ESP wire contract (fixed; owned by plugin-xte-dcdu firmware)

TCP, bridge dials `esp32_host:4711`, ESP accepts one client. Little-endian 18-byte header:
`u32 magic 0x55444344 | u8 version 0x01 | u8 type | u32 seq | u16 width | u16 height |
u32 payload_len`.
- `0x02` heartbeat, no payload; ESP drops link after 5 s silence → send every 2 s idle.
- `0x04` raw RGB565 LE, payload exactly `w*h*2` (else ESP closes).
- `0x03` ESP→bridge button event: width = button id 0–7, height = 1 pressed / 0 released.
- Only one client: the X-Plane plugin and the bridge cannot be connected at once.

## 6. Config (`msfs-dcdu.ini`, next to the exe)

```ini
[glassout]
host = 127.0.0.1
port = 8787
app_key = demo
connection_type = viewer      ; viewer | process
panel = DCDU                  ; exact panel id, or case-insensitive name match
candidate_pick = 0
target_fps = 10

[esp]
host = 192.168.20.78          ; IP or mDNS name
port = 4711

[image]
encoding = raw                ; raw (0x04) | jpeg (0x01)
jpeg_quality = 85
esp_idle_release_s = 30
crop =                        ; optional x,y,w,h in panel pixels
diff_tolerance = 24
min_send_interval_ms = 250
full_refresh_s = 30

[log]
level = normal                ; quiet | normal | verbose
file =                        ; optional log file path

[button.0]
lvar = S_DCDU1_PGUP
value_press = 1
value_release = 0
send_release = true
; ... button.1 – button.7 as in §4.4
```

## 7. Testing

- Unit (doctest): wire pack/parse, GlassOut binary frame parser (truncated, idLen 0/255,
  oversized), JSON message parsing incl. older-engine missing fields, panel_select, image
  scaling (golden RGB565 output from fixture JPEGs), change_detect tolerance, send_policy
  timing (injected clock — no sleeps), config validation errors.
- Integration: fake GlassOut WS server (replays recorded fixture JPEGs) + fake ESP TCP server
  that enforces the §5 contract and asserts the reconstructed frame; fake ESP sends button
  events, a `SimLink` test double records L:var writes. Reconnect scenarios for both links.
- Manual on hardware: picture correct (colours not swapped, orientation right), latency feel,
  each button in the Fenix, restart-order matrix, bytes/s stats.

## 8. Dependencies

Approved: MSFS 2024 SimConnect SDK (not installed yet on this PC — needed to build),
WinHTTP (OS), libjpeg-turbo (fetched + built by CMake; builds without NASM, SIMD off — fine
for small frames).
**Need approval:** `nlohmann/json` (single header, MIT) for GlassOut JSON messages;
`doctest` (single header, MIT) for tests. Alternative is hand-written JSON parsing — not
recommended.

## 9. Left to the builder

Thread/mailbox details, exact log format, backoff constants, tile size, CMake layout,
how SimConnect SDK path is found (env var `MSFS2024_SDK` or CMake cache var).

## 10. Open

1. SimConnect SDK must be installed (MSFS 2024 SDK from the sim's dev mode / Flightsimulator
   SDK site).
2. Page/message button directions — confirm in sim.
3. appKey before public release — ask GlassOut author.
