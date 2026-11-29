"""Generate build-local const C resources from the hash-locked EAF catalog."""
import argparse
import hashlib
import json
import struct
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--output", type=Path, required=True)
parser.add_argument("--baseline", action="store_true", help="Generate the original catalog for comparison")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
if not args.baseline:
    from embed_square import generate
    generate(root, args.output)
    raise SystemExit(0)
manifest = json.loads((root / "source-manifest.json").read_text(encoding="utf-8"))
catalog_bytes = (root / "assets/emote.json").read_bytes()
if hashlib.sha256(catalog_bytes).hexdigest() != manifest["catalog_sha256"]:
    raise ValueError("EAF semantic catalog hash mismatch")
layout_bytes = (root / "assets/layout.json").read_bytes()
if hashlib.sha256(layout_bytes).hexdigest() != manifest["layout_sha256"]:
    raise ValueError("EAF layout hash mismatch")
out = ['// Generated from source-manifest.json; do not edit.',
       '#include "app_companion_assets.h"', '#include <string.h>']
catalog = json.loads(catalog_bytes)
entries = {item["emote"]: item for item in catalog}
sources = {item["file"]: (root / "assets", item) for item in manifest["assets"]}
if not args.baseline:
    trial = json.loads((root / "trial/manifest.json").read_bytes())
    for item in trial["assets"]:
        name = item["file"]
        if name in sources or Path(name).name != name:
            raise ValueError(f"Invalid trial filename: {name}")
        start, end = item["loop_frames"]
        period = item["period_ms"]
        if not (0 <= start < end <= item["frames"] <= 256 and 0 < period <= 1000):
            raise ValueError(f"Invalid trial timing: {name}")
        sources[name] = (root / "trial", item)
        for semantic in item["semantics"]:
            entry = entries[semantic]
            if entry.get("fill_square"):
                raise ValueError(f"Duplicate trial binding: {semantic}")
            entry.update(src=name, period_ms=period, loop=True, loop_start=start,
                         loop_end=end, fill_square=True)

symbols = {}
used = {item["src"] for item in catalog} | {"listen.eaf"}
for number, (name, (directory, entry)) in enumerate(sources.items()):
    raw = (directory / name).read_bytes()
    if len(raw) != entry["bytes"] or hashlib.sha256(raw).hexdigest() != entry["sha256"]:
        raise ValueError(f"EAF asset hash mismatch: {name}")
    if "frames" in entry and directory.name == "trial" and struct.unpack_from("<I", raw, 4)[0] != entry["frames"]:
        raise ValueError(f"EAF frame count mismatch: {name}")
    if name not in used:
        continue
    symbol = f"asset_{number}"
    symbols[name] = symbol
    out.append(f'static const uint8_t {symbol}_data[] = {{')
    out.extend(','.join(f'0x{byte:02x}' for byte in raw[pos:pos+32]) + ',' for pos in range(0, len(raw), 32))
    out.append('};')
    out.append(f'static const app_companion_asset_t {symbol} = '
               f'{{{symbol}_data, sizeof({symbol}_data), "{entry["file"]}"}};')
out.append('static const app_companion_emote_t catalog[] = {')
for entry in catalog:
    if entry["fps"] != 20:
        raise ValueError("The fixed catalog requires 20 fps")
    out.append(f'{{"{entry["emote"]}", &{symbols[entry["src"]]}, {entry.get("period_ms", 50)}U, '
               f'{str(entry["loop"]).lower()}, {entry.get("loop_start", 0)}U, {entry.get("loop_end", 0)}U, '
               f'{str(entry.get("fill_square", False)).lower()}, NULL}},')
out.extend(['};',
    'const app_face_pack_t *app_companion_face_pack(void) { return NULL; }',
    'size_t app_companion_assets_count(void) { return sizeof(catalog)/sizeof(catalog[0]); }',
    'const app_companion_emote_t *app_companion_assets_at(size_t n) {',
    '    return n < app_companion_assets_count() ? &catalog[n] : NULL;', '}',
    'const app_companion_emote_t *app_companion_assets_find(const char *name) {',
    '    if (name == NULL) return NULL;',
    '    for (size_t n = 0; n < app_companion_assets_count(); ++n)',
    '        if (strcmp(name, catalog[n].name) == 0) return &catalog[n];',
    '    return NULL;', '}',
    f'const app_companion_asset_t *app_companion_assets_listen(void) {{ return &{symbols["listen.eaf"]}; }}',
])
args.output.parent.mkdir(parents=True, exist_ok=True)
args.output.write_text('\n'.join(out) + '\n', encoding='utf-8')
