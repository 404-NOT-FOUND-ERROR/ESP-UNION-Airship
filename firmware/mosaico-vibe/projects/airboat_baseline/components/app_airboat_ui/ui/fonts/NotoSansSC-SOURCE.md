# Noto Sans SC

Source: existing DeskBot LVGL test font, tests/src/test_files/fonts/noto/NotoSansSC-Regular.ttf.
Upstream: https://github.com/notofonts/noto-cjk
License: SIL Open Font License 1.1, see NotoSansSC-OFL.txt.
SHA-256: ae82f4e2a55e1316a55bcc1d05e9555ce08d8bda07e893b486896b626fd852ff

`tools/prepare-dialogue-font.py` produces AirBoat-CJK.ttf, dialogue-charset.txt
and the private coverage header. The subset has an internal AirBoat name, in
accordance with the source font's reserved name. Metadata and hashes are in
dialogue-font.json. Coverage is 7,543 characters: ASCII, GB2312 and explicit
punctuation. Characters outside this set render as `?`.

GSP compiles the two subtitle labels at 17 px. `gspc font-link` moves the
precompiled GFB glyphs into airboat-dialogue-fonts.gspb, linked read-only into
application flash. The UI resource partition receives the smaller linked scene.
Native preview embeds the same compiled glyphs directly in its bundle. Neither
source TTF nor the subset TTF is loaded on-device; FreeType is not enabled.

The catalog and linked scene are a single versioned release pair. Include both
in a system-update whenever the scene, charset or font changes. Existing
partition sizes remain unchanged.
