# msfs-dcdu

Shows the live **Fenix A320 DCDU** from **MSFS 2024** on a **Guition JC3248W535C**
(ESP32-S3 + 3.5" 480×320 display) over Wi-Fi, and makes the display's 8 push-buttons work
the Fenix DCDU.

`msfs-dcdu.exe` is a small Windows console program that runs on the sim PC:

```
MSFS ──> GlassOut (captures the DCDU panel) ──WebSocket──> msfs-dcdu.exe
                                                     │  480×320 frames, only when changed
                                                     ▼
                                       JC3248W535C over Wi-Fi (TCP 4711)
                                                     │  button presses
                                                     ▼
                                   msfs-dcdu.exe ──SimConnect──> Fenix L:vars
```

The display runs the firmware from
[plugin-xte-dcdu](https://github.com/rodavrow/plugin-xte-dcdu) (the same firmware works with
the X-Plane plugin; only one of the two can use the display at a time).

> **Status:** early, but working end to end with MSFS 2024, the Fenix A320, GlassOut and a
> real JC3248W535C over Wi-Fi. Still to be confirmed in the sim: the message and line-select
> keys (the page keys are confirmed).

## Requirements

- Windows 10/11 x64, MSFS 2024, Fenix A320.
- [GlassOut](https://glassout.flyingart.dev/) installed and running, **as administrator**
  (otherwise it cannot capture panels), with its add-on in the MSFS Community folder.
  A licensed GlassOut app removes the DEMO watermark for every client, including this one.
- The JC3248W535C flashed with the plugin-xte-dcdu firmware and on your Wi-Fi.
  Give it a fixed IP (DHCP reservation).
- For the buttons: a build made with the MSFS 2024 SDK (see *Build*). Builds without the
  SDK show the DCDU but only log button presses.

## Setup

1. Copy `msfs-dcdu.ini.example` to `msfs-dcdu.ini` next to `msfs-dcdu.exe`.
2. Set `[esp] host` to the display's IP address.
3. Start GlassOut and load a flight in the Fenix. GlassOut's `dcdu` panel holds both DCDUs
   (captain's on top), so in GlassOut make a **fragment** of the captain's half and name it,
   for example `CPT DCDU`.
4. Put that name into `[glassout] panel` and run `msfs-dcdu.exe`. It logs every fragment
   and panel GlassOut offers, for example:
   ```
   GlassOut fragments (1):
     name="CPT DCDU"  panel=dcdu  x=1 y=0  508x343  (active profile)
   ```
   A fragment name wins over panel names and brings its own crop. Without a fragment, use
   `panel = dcdu` and `[image] crop = 1, 0, 508, 343`. If you change the fragment in GlassOut,
   restart the bridge to pick it up.
5. Check each button in the cockpit. If the page or message buttons go the wrong way, swap
   the `lvar` lines of `[button.0]`/`[button.1]` or `[button.6]`/`[button.7]`.

All settings are documented in [`msfs-dcdu.ini.example`](msfs-dcdu.ini.example).

### Buttons

| Button | Pin  | DCDU key (position)        | Default Fenix L:var |
|--------|------|----------------------------|---------------------|
| 7      | IO14 | MSG- (left, 1st from top)  | `S_DCDU1_MSGUP`     |
| 6      | IO9  | MSG+ (left, 2nd)           | `S_DCDU1_MSGDWN`    |
| 5      | IO46 | LSK1 (left, 3rd)           | `S_DCDU1_LSK1L`     |
| 4      | IO16 | LSK2 (left, bottom)        | `S_DCDU1_LSK2L`     |
| 0      | IO5  | PGE- (right, 1st from top) | `S_DCDU1_PGUP`      |
| 1      | IO6  | PGE+ (right, 2nd)          | `S_DCDU1_PGDN`      |
| 2      | IO7  | RSK1 (right, 3rd)          | `S_DCDU1_LSK1R`     |
| 3      | IO15 | RSK2 (right, bottom)       | `S_DCDU1_LSK2R`     |

L:var names come from the
[YourControls Fenix A320 profile](https://github.com/D1ngtalk/Yourcontrols-config-for-Fenixsim-A320)
("DCDU1" section). Use `S_DCDU2_*` for the first officer's DCDU.

### What the log tells you

| Message | Meaning |
|---------|---------|
| `engine not reachable on port 8787` | GlassOut is not running (or a different host/port). |
| `not running as administrator` | Restart GlassOut as administrator. |
| `cannot find its MSFS add-on yet` | GlassOut add-on missing from Community, or no flight loaded. |
| `panel '...' not found` | Set `[glassout] panel` to one of the listed ids/names. |
| `releasing the display` | No DCDU frames for `esp_idle_release_s`; the display is free for X-Plane. |
| `stats: ... KB/s to display` | Throughput, every 10 s while frames flow. |

## Build

Needs Visual Studio 2022 or 2026 (C++ workload) and CMake ≥ 3.24. Dependencies
(nlohmann/json, doctest, libjpeg-turbo) are downloaded and checked by SHA-256 during
configure.

```
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

For working buttons, install the MSFS 2024 SDK and point the build at it, either with the
`MSFS2024_SDK` environment variable or `-DMSFS_SDK="C:/MSFS 2024 SDK"`. Configure prints
`SimConnect: <path>` when it is found; `SimConnect.dll` is copied next to the exe.
CI and release builds on GitHub do not have the SDK, so they use the null simulator backend.

## Wire protocol

The display protocol is owned by the plugin-xte-dcdu firmware: an 18-byte little-endian
header (magic `0x55444344`, version 1), raw RGB565 frames (type `0x04`), JPEG (`0x01`),
heartbeats (`0x02`) and button events from the display (`0x03`). See
`src/core/wire.hpp` and [the design](docs/specs/2026-12-05-msfs-dcdu-bridge-design.md).

## Licence

GPL-3.0-or-later. See [LICENSE](LICENSE).
