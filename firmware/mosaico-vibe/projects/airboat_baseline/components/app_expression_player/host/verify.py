"""Compare the actual C EAF decoder/compositor with DeskBot's bounded oracle."""
from __future__ import annotations
import hashlib
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

COMPONENT = Path(__file__).resolve().parents[1]
PROJECT = COMPONENT.parents[1]
WORKSPACE = PROJECT.parents[1]
ROOT = WORKSPACE.parents[1]
ASSETS = PROJECT / 'components/app_companion_assets'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path, required=True, help='New evidence directory')
OUTPUT = parser.parse_args().output.resolve()
OUTPUT.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(ROOT.parent / 'DeskBot'))
from protocol.eaf_preview import decode_eaf, compose_display_frame

zig = WORKSPACE / '.tools/host-compiler/ziglang/zig.exe'
cache = WORKSPACE / '.tools/airboat-zig-cache'
os.environ['ZIG_LOCAL_CACHE_DIR'] = str(cache / 'local')
os.environ['ZIG_GLOBAL_CACHE_DIR'] = str(cache / 'global')
generated = OUTPUT / 'assets.c'
exe = OUTPUT / 'test_player.exe'
subprocess.run([sys.executable, str(ASSETS / 'tools/embed.py'), '--baseline', '--output', str(generated)], check=True)
subprocess.run([str(zig), 'cc', '-std=c11', '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror',
    '-I'+str(COMPONENT / 'include'), '-I'+str(COMPONENT / 'private'), '-I'+str(ASSETS / 'include'),
    str(COMPONENT / 'app_expression_player.c'), str(COMPONENT / 'afm_renderer.c'), str(COMPONENT / 'eaf_decoder.c'), str(generated),
    str(COMPONENT / 'host/test_player.c'), '-o', str(exe)], check=True)
run = subprocess.run([str(exe), str(OUTPUT)], check=True, capture_output=True, text=True)
(OUTPUT / 'native.log').write_text(run.stdout + run.stderr, encoding='utf-8')
observed = {}
for line in run.stdout.splitlines():
    if line.startswith('frame: '):
        _, name, frame, digest = line.split()
        observed[name, int(frame)] = digest


def fnv(data: bytes) -> str:
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return f'{value:016x}'


decoded = {}
for item in json.loads((ASSETS / 'source-manifest.json').read_text())['assets']:
    animation = decode_eaf(ASSETS / 'assets' / item['file'])
    decoded[item['file']] = animation
    for index, frame in enumerate(animation.frames):
        assert observed[item['file'], index] == fnv(frame), (item['file'], index)
checks = ['happy', 'eat', 'look_left', 'idle', 'listen']
for name in checks:
    semantic = 'neutral' if name == 'listen' else name
    catalog = json.loads((ASSETS / 'assets/emote.json').read_bytes())
    file = next(item['src'] for item in catalog if item['emote'] == semantic)
    anim = decoded[file]
    rgba = bytearray(compose_display_frame(anim.frames[5], anim.width, anim.height,
                                          object_kind='eye' if anim.width < 200 else 'dialog'))
    if name == 'listen':
        overlay = decoded['listen.eaf']
        extra = compose_display_frame(overlay.frames[3], overlay.width, overlay.height, object_kind='listen')
        for i in range(0, len(extra), 4):
            if extra[i + 3]: rgba[i:i + 4] = extra[i:i + 4]
    expected = bytearray()
    for i in range(0, len(rgba), 4):
        r, g, b, a = rgba[i:i + 4]
        pixel = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3) if a else 0
        expected.extend(pixel.to_bytes(2, 'little'))
    actual = (OUTPUT / f'{name}.rgb565').read_bytes()
    assert actual == expected, f'Layout mismatch: {name}'
result = {'status': 'passed', 'unique_assets': len(decoded),
          'unique_frames': sum(len(anim.frames) for anim in decoded.values()),
          'pixel_layouts': checks, 'rules': ['wraparound', 'once_hold', 'idle_hold', 'loop',
          'neutral_entry', 'listen_15fps', 'listen_survives_blink_completion',
          'listen_overlay', 'cancel', 'leave_pause', 'return_restart', '50_lifecycles',
          'malformed', 'capacity', 'partitioned_draw'],
          'decoder_oracle_sha256': hashlib.sha256((ROOT.parent / 'DeskBot/protocol/eaf_preview.py').read_bytes()).hexdigest(),
          'device_operations': 0}
(OUTPUT / 'validation.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
print(json.dumps(result))
