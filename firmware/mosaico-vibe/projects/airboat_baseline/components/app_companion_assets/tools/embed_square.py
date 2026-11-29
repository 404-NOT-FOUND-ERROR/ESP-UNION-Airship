"""Validate the pinned AFM1 pair and compile its JSON into immutable C tables."""
import hashlib
import json
import struct
from pathlib import Path

EXPECTED = '1b835f35bd1cb71d08590f3027fba25d2892a8ec5bb7f56a5145e3be16ea359b'

def generate(root: Path, output: Path):
    pair = root / 'square-pop'
    raw = (pair / 'square-pop.afm').read_bytes()
    manifest = json.loads((pair / 'manifest.json').read_text(encoding='utf-8'))
    assert hashlib.sha256(raw).hexdigest() == manifest['binary_sha256'] == EXPECTED
    assert struct.unpack_from('<4sIII', raw) == (b'AFM1', 1, len(manifest['sprites']), len(raw)-16)
    assert manifest['canvas'] == 480 and manifest['fps'] == 25
    assert manifest['authored_transitions'] and manifest['transition_frames'] == 19
    out = ['// Generated from pinned Square Pop AFM1 + manifest; do not edit.',
           '#include "app_companion_assets.h"', '#include <string.h>']
    def binary(symbol, data):
        out.append(f'static const uint8_t {symbol}[] = {{')
        out.extend(','.join(str(v) for v in data[pos:pos+48])+',' for pos in range(0,len(data),48))
        out.append('};')
    binary('square_data', raw)
    for i,s in enumerate(manifest['sprites']):
        assert 0 < s['w'] <= 480 and 0 < s['h'] <= 480
        assert 0 <= s['offset'] and s['offset']+s['bytes'] <= len(raw)-16
        data=raw[16+s['offset']:16+s['offset']+s['bytes']]
        at=written=0
        decoded=bytearray()
        while at<len(data):
            token=data[at]; at+=1
            if s['palette'] is None:
                count=(token&15)+1
                if count==16: count+=data[at]; at+=1
                value=token>>4
            else:
                count=token
                value=data[at]
                assert value<len(s['palette']); at+=1
            assert count>0
            written+=count
            decoded.extend(bytes([value])*count)
            assert written<=s['w']*s['h']
        assert written==s['w']*s['h']
        assert hashlib.sha256(decoded).hexdigest()==s['sha256']
        if s['palette'] is not None:
            values=[int.from_bytes(bytes(c),'big') for c in s['palette']]
            out.append(f'static const uint32_t palette_{i}[] = {{'+','.join(f'0x{v:08x}U' for v in values)+'};')
    out.append('static const app_face_sprite_t sprites[] = {')
    for i,s in enumerate(manifest['sprites']):
        palette='NULL' if s['palette'] is None else f'palette_{i}'
        out.append('{%d,%d,%dU,%dU,%s,%d},'%(s['w'],s['h'],s['offset'],s['bytes'],palette,len(s['palette'] or [])))
    out.append('};')
    def ref(r):
        if r is None: return '{APP_FACE_NO_SPRITE,0,0,0,0,0}'
        i,x,y,right,bottom,flip=r
        s=manifest['sprites'][i]
        assert 0<=x<right<=480 and 0<=y<bottom<=480 and flip in (0,1)
        assert (right-x,bottom-y)==(s['w'],s['h'])
        return '{'+','.join(str(v) for v in r)+'}'
    for key,c in manifest['clips'].items():
        assert len(c['keyframes'])==c['body_frames']
        assert len(c['entry_keyframes'])==len(c['exit_keyframes'])==19
        for stage,field in [('entry','entry_keyframes'),('body','keyframes'),('exit','exit_keyframes')]:
            out.append(f'static const app_face_pose_t {key}_{stage}[] = {{')
            for p in c[field]:
                assert len(p['layers'])==4
                for r in filter(None,p['layers']): assert manifest['sprites'][r[0]]['palette'] is None
                out.append('{{'+','.join(ref(r) for r in p['layers'])+'},'+ref(p['accent'])+'},')
            out.append('};')
        out.append(f'static const app_face_clip_t clip_{key} = {{ {key}_entry,{key}_body,{key}_exit,{c["body_frames"]},19,0x{c["color"][1:]}U }};')
    out.append('static const app_face_pack_t pack = {square_data,sizeof(square_data),sprites,sizeof(sprites)/sizeof(sprites[0]),0x28cf60U};')
    out.append('const app_face_pack_t *app_companion_face_pack(void) { return &pack; }')
    out.append(f'const char *app_companion_catalog_sha256(void) {{ return "{EXPECTED}"; }}')
    out.append('static const app_companion_asset_t square_asset = {square_data,sizeof(square_data),"square-pop.afm"};')
    # Preserve event semantics/once-vs-loop policy. Only the visual source is aliased.
    catalog=json.loads((root/'assets/emote.json').read_text(encoding='utf-8'))
    catalog.append({'emote':'listening','loop':True})
    out.append('static const app_companion_emote_t catalog[] = {')
    for e in catalog:
        name=e['emote']; actual=manifest['aliases'].get(name,name); c=manifest['clips'][actual]
        loop=e['loop'] or name in ('idle','neutral')
        out.append(f'{{"{name}",&square_asset,40U,{str(loop).lower()},19U,{19+c["body_frames"]}U,true,&clip_{actual}}},')
    out.append('};')
    old=json.loads((root/'source-manifest.json').read_text(encoding='utf-8'))
    listen=next(i for i in old['assets'] if i['file']=='listen.eaf')
    audio=(root/'assets/listen.eaf').read_bytes()
    assert len(audio)==listen['bytes'] and hashlib.sha256(audio).hexdigest()==listen['sha256']
    binary('listen_data',audio)
    out.extend(['static const app_companion_asset_t listen_asset={listen_data,sizeof(listen_data),"listen.eaf"};',
        'const app_companion_asset_t *app_companion_assets_listen(void) {return &listen_asset;}',
        'size_t app_companion_assets_count(void) {return sizeof(catalog)/sizeof(catalog[0]);}',
        'const app_companion_emote_t *app_companion_assets_at(size_t n) {return n<app_companion_assets_count()?&catalog[n]:NULL;}',
        'const app_companion_emote_t *app_companion_assets_find(const char *name) {',
        '    if (name) {',
        '        for (size_t n=0;n<app_companion_assets_count();++n) {',
        '            if (!strcmp(name,catalog[n].name)) return &catalog[n];',
        '        }',
        '    }',
        '    return NULL;', '}'])
    output.parent.mkdir(parents=True,exist_ok=True)
    output.write_text('\n'.join(out)+'\n',encoding='utf-8')
