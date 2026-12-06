# Changelog

## Unreleased

- First version of the bridge: GlassOut DCDU panel → 480×320 RGB565 (or JPEG) frames to the
  JC3248W535C over the XTE-DCDU protocol, sent only on change; display buttons → Fenix
  L:var writes through SimConnect (when built with the MSFS 2024 SDK).
- `[glassout] panel` can name a GlassOut fragment; its panel and rectangle are used, so the
  crop is set up once, in GlassOut. Fragments are listed in the log.
- Fixed: the logged panel list was cut off at 1 KB (22 panels with the Fenix).
- Fixed: a false "GlassOut is not running as administrator" warning; the engine's state
  messages were read from the wrong place.
- Tested end to end with MSFS 2024, the Fenix A320, GlassOut and a real JC3248W535C.
