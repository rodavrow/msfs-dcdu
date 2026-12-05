# msfs-dcdu

Windows bridge that shows the live MSFS 2024 Fenix A320 DCDU on a Guition JC3248W535C
(ESP32-S3, 480×320) over Wi-Fi, using [GlassOut](https://glassout.flyingart.dev/) for the
picture and SimConnect for the DCDU buttons. Uses the firmware from
[plugin-xte-dcdu](https://github.com/rodavrow/plugin-xte-dcdu).

Work in progress — see `docs/specs/` for the design.

## Build

```
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## Licence

GPL-3.0-or-later. See `LICENSE`.
