#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare an isolated, hash-pinned CSI diagnostics patch; never edit mainline."""
import argparse
import difflib
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

BASE = "f1a41e6516a628330bdd21ba3dbc8b31816a5efd"
FILES = ("components/app_network/network_csi.c",
         "components/app_network/include/app_network_csi.h",
         "components/app_network/CMakeLists.txt",
         "components/app_remote/remote_protocol.c")


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"unexpected source anchor: {old[:70]}")
    return text.replace(old, new, 1)


def prepare(source, output):
    root = Path(__file__).resolve().parents[2]
    source, output = source.resolve(), output.resolve()
    if output == source or source in output.parents:
        raise ValueError("candidate output must be outside the application checkout")
    if output.exists():
        raise ValueError("output exists; use a new candidate directory")
    diff = []
    hashes = []
    candidates = {}
    for path in FILES:
        raw = subprocess.check_output(["git", "-C", str(source), "show", f"{BASE}:{path}"])
        before = raw.decode("utf-8")
        text = before
        if path.endswith("/app_network_csi.h"):
            text = replace_once(text, '#include "app_network.h"',
                                '#include "app_network.h"\n#include "app_csi_diag.h"')
            text = replace_once(text, '    bool available, exportable;',
                                '    bool available, exportable;\n    app_csi_diag_view_t diagnostics;')
        elif path.endswith("CMakeLists.txt"):
            text = replace_once(text, "esp_timer lwip", "esp_timer lwip app_csi_runtime")
        elif path.endswith("/remote_protocol.c"):
            text = replace_once(text, '        return 200;\n    }\n#endif\n    const bool radio_status',
                '''        /* Compact counters fit the existing reply; full details stay in JSONL. */
        const size_t used=strlen(response);
        if (used<2 || used+128U>=capacity) return 500;
        snprintf(response+used-2,capacity-used+2,
            ",\\"rx_callbacks\\":%lu,\\"rx_admitted\\":%lu,\\"status_requests\\":%lu}}",
            (unsigned long)v.diagnostics.callbacks,(unsigned long)v.diagnostics.admitted,
            (unsigned long)v.diagnostics.status_requests);
        return 200;
    }
#endif
    const bool radio_status''')
        else:
            text = replace_once(text, '#include "app_csi_s31.h"',
                                '#include "app_csi_s31.h"\n#include "app_csi_diag.h"')
            text = replace_once(text, '    app_csi_frame_t *frames;\n    app_csi_snapshot_t initial, final;',
                '    app_csi_frame_t *frames;\n    app_csi_snapshot_t initial, final;\n    app_csi_diag_view_t diag_initial, diag_final;')
            text = replace_once(text, 'static unsigned next_nonce;',
                '''/* Process-lifetime storage survives callbacks from an older registration.
 * Per-run counters are snapshot differences; length extrema span this context. */
static app_csi_diag_t receiver_diag;
_Static_assert(APP_CSI_DIAG_PAYLOAD_MAX == APP_CSI_PAYLOAD_MAX, "payload bounds differ");

static app_csi_diag_view_t diag_difference(const app_csi_diag_view_t *a,
    const app_csi_diag_view_t *b)
{
    app_csi_diag_view_t v=*b;
#define DELTA(f) v.f=b->f-a->f
    DELTA(callbacks); DELTA(admitted); DELTA(gate_closed); DELTA(null_info);
    DELTA(rx_error); DELTA(empty_payload); DELTA(oversize);
    DELTA(format_zero); DELTA(format_other); DELTA(status_requests);
#undef DELTA
    return v;
}
static unsigned next_nonce;''')
            text = replace_once(text, '''    if (context && (unsigned)(uintptr_t)context == atomic_load(&admitted)) {''',
                '''    const bool allowed=context && (unsigned)(uintptr_t)context==atomic_load(&admitted);
    app_csi_diag_receive(&receiver_diag,allowed,info!=NULL,
        info ? info->rx_ctrl.rx_state : 0,info && info->buf,
        info ? info->len : 0,info ? info->rx_ctrl.cur_bb_format : 0);
    if (allowed) {''')
            text = replace_once(text, '    const uint32_t nonce=++next_nonce;',
                '    app_csi_diag_read(&receiver_diag,&c->diag_initial);\n    const uint32_t nonce=++next_nonce;')
            text = replace_once(text, '''                c->view.state=APP_NETWORK_CSI_FROZEN;''',
                '''                app_csi_diag_read(&receiver_diag,&c->diag_final);
                c->view.diagnostics=diag_difference(&c->diag_initial,&c->diag_final);
                c->view.state=APP_NETWORK_CSI_FROZEN;''')
            text = replace_once(text, '''    *out=c->view;
    xSemaphoreGive(c->lock);
    return ok;''',
                '''    if (action==APP_NETWORK_CSI_READ && c->view.state==APP_NETWORK_CSI_ACTIVE)
        app_csi_diag_status_request(&receiver_diag);
    *out=c->view;
    if (c->view.state==APP_NETWORK_CSI_ACTIVE || c->view.state==APP_NETWORK_CSI_STOPPING) {
        app_csi_diag_view_t current;
        app_csi_diag_read(&receiver_diag,&current);
        out->diagnostics=diag_difference(&c->diag_initial,&current);
    }
    xSemaphoreGive(c->lock);
    return ok;''')
            text = replace_once(text, '    const bool simulated=c->simulated;',
                '    const bool simulated=c->simulated;\n    const app_csi_diag_view_t diagnostics=c->view.diagnostics;')
            # Append nested diagnostics without another large stack buffer.
            anchor = '''                final.invalid_drops-initial.invalid_drops,final.old_run_drops-initial.old_run_drops);'''
            text = replace_once(text, anchor, anchor + '''
            if (n<=1 || (size_t)n>=room) return 0;
            n-=2; /* Replace final brace/newline with an additional field. */
            const int prefix=snprintf(line+n,room-(size_t)n,",\\"diagnostics\\":");
            if (prefix<0 || (size_t)prefix>=room-(size_t)n) return 0;
            n+=prefix;
            const size_t extra=app_csi_diag_json(&diagnostics,line+n,room-(size_t)n);
            if (!extra || (size_t)n+extra+3U>room) return 0;
            n+=(int)extra;
            line[n++]='}'; line[n++]='\\n'; line[n]='\\0';''')
        candidates[path] = text
        diff.extend(difflib.unified_diff(before.splitlines(True), text.splitlines(True),
                                        fromfile=f"a/{path}", tofile=f"b/{path}"))
        hashes.append({"path": path, "base_sha256": hashlib.sha256(raw).hexdigest(),
                       "candidate_sha256": hashlib.sha256(text.encode("utf-8")).hexdigest()})
    output.mkdir(parents=True)
    for path, text in candidates.items():
        destination = output / path
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text(text, encoding="utf-8", newline="")
    runtime = root / "components/app_csi_runtime"
    shutil.copytree(runtime, output / "components/app_csi_runtime",
                    ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
    (output / "diagnostics.patch").write_text("".join(diff), encoding="utf-8", newline="")
    receipt = {"schema": "airboat.csi.candidate.v1", "base_commit": BASE,
               "sdk_commit": "7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe",
               "mode": "isolated-source-overlay", "device_operations": False, "files": hashes}
    (output / "candidate.json").write_text(json.dumps(receipt, indent=2)+"\n", encoding="utf-8")
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    prepare(args.source, args.out)
    print(f"Prepared isolated candidate: {args.out}")
