"""Verify the public checkout's documentation, firmware inputs and expression pack."""
from __future__ import annotations

import hashlib
import json
import re
import struct
from pathlib import Path
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / 'firmware/mosaico-vibe/projects/airboat_baseline'


def digest(path: Path) -> str:
    data = path.read_bytes()
    try:
        data.decode('utf-8')
    except UnicodeDecodeError:
        pass
    else:
        if b'\0' not in data:
            data = data.replace(b'\r\n', b'\n')
    return hashlib.sha256(data).hexdigest()


def main() -> None:
    pack = ROOT / 'expression-library/assets/square-pop'
    manifest = json.loads((pack / 'manifest.json').read_bytes())
    binary = pack / 'square-pop.afm'
    assert digest(binary) == manifest['binary_sha256'] == '1b835f35bd1cb71d08590f3027fba25d2892a8ec5bb7f56a5145e3be16ea359b'
    assert len(manifest['clips']) == 21
    assert manifest['canvas'] == 480 and manifest['fps'] == 25
    assert manifest['authored_transitions'] and manifest['transition_frames'] == 19
    assert struct.unpack_from('<4sIII', binary.read_bytes()) == (b'AFM1', 1, len(manifest['sprites']), binary.stat().st_size - 16)
    assert digest(APP / 'components/app_companion_assets/square-pop/square-pop.afm') == digest(binary)

    records = json.loads((ROOT / 'docs/evidence/application-source.json').read_bytes())
    for record in records:
        assert digest(APP / record['path']) == record['sha256'], record['path']

    dependencies = [
        ROOT / 'research/concept/20261116-wake-word-audit/esp-sr/lib/esp32s31/libwakenet.a',
        ROOT / 'research/concept/20261109-person-follow-p0/esp-dl-512ed0b/esp-dl/fbs_loader/lib/esp32s31/libfbs_model.a',
        APP / 'components/app_audio/private/music_tracks.inc',
        APP.parent.parent / '.agents/skills/idf-low-noise-build/SKILL.md',
    ]
    for path in dependencies:
        assert path.is_file(), path

    checked_links = 0
    docs = [ROOT / 'README.md', ROOT / 'README_CN.md', ROOT / 'AGENTS.md']
    docs += list((ROOT / 'docs').rglob('*.md')) + list((ROOT / 'hardware').rglob('*.md'))
    for path in docs:
        content = path.read_text(encoding='utf-8')
        targets = re.findall(r'\]\(([^)]+)\)', content) + re.findall(r'(?:src|href)="([^"]+)"', content)
        for target in targets:
            target = target.strip('<>')
            split = urlsplit(target)
            if split.scheme or not split.path or target.startswith('#'):
                continue
            resolved = (path.parent / unquote(split.path)).resolve()
            assert resolved.is_relative_to(ROOT), f'{path.relative_to(ROOT)} -> {target}'
            assert resolved.exists(), f'{path.relative_to(ROOT)} -> {target}'
            checked_links += 1

    # Verify static preview resources too; the collection uses several shared players.
    preview = ROOT / 'expression-library/docs/product/expression-square-review.html'
    for target in re.findall(r'(?:src|href)="([^"]+)"', preview.read_text(encoding='utf-8')):
        split = urlsplit(target)
        if split.scheme or not split.path:
            continue
        assert (preview.parent / unquote(split.path)).is_file(), target
        checked_links += 1

    print(f'PASS: {len(records)} firmware input hashes; Square Pop 21 clips; {checked_links} local links')


if __name__ == '__main__':
    main()
