#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host-test an isolated fixed-version overlay against the original C owners."""
import argparse
import json
import os
from pathlib import Path
import subprocess


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source",type=Path,required=True)
    parser.add_argument("--candidate",type=Path,required=True)
    parser.add_argument("--zig",type=Path,required=True)
    args=parser.parse_args()
    source=args.source.resolve()
    candidate=args.candidate.resolve()
    root=Path(__file__).resolve().parents[2]
    out=candidate/"checks"
    out.mkdir(exist_ok=True)
    env=dict(os.environ)
    env["ZIG_LOCAL_CACHE_DIR"]=str(root/".build/zig-cache/local")
    env["ZIG_GLOBAL_CACHE_DIR"]=str(root/".build/zig-cache/global")
    network=source/"components/app_network"
    csi=source/"components/app_csi_probe"
    runtime=root/"components/app_csi_runtime"
    flags=["-std=c11","-O2","-UNDEBUG","-Wall","-Wextra","-Werror",
           "-I"+str(network/"host/csi_fixture"),
           "-I"+str(candidate/"components/app_network/include"),
           "-I"+str(network/"include"),"-I"+str(csi/"include"),
           "-I"+str(csi/"host/compat"),"-I"+str(runtime/"include")]
    results=[]

    def run(name,command):
        proc=subprocess.run([str(v) for v in command],env=env,capture_output=True,
                            text=True,encoding="utf-8",errors="replace")
        results.append({"name":name,"exit_code":proc.returncode,
                        "stdout":proc.stdout,"stderr":proc.stderr})
        if proc.returncode:
            (out/"results.json").write_text(json.dumps(results,indent=2),encoding="utf-8")
            raise RuntimeError(proc.stdout+proc.stderr)
        print(f"{name}: PASS")
        return proc.stdout

    # Use the exact original owner test at the pinned base commit.
    base=json.loads((candidate/"candidate.json").read_text())["base_commit"]
    test=out/"test_owner.c"
    text=subprocess.check_output(["git","-C",str(source),"show",
        f"{base}:components/app_network/host/test_csi_owner.c"]).decode()
    # Add observable assertions and retain the zero-frame diagnostic export.
    text=text.replace("    export_capture(&s,4,NULL);",
        '''    FILE *zero=fopen("simulated-zero.jsonl","wb"); assert(zero);
    export_capture(&s,4,zero); fclose(zero);
    assert(!read_status(&s).diagnostics.callbacks);''')
    text=text.replace("    export_capture(&s,1,f);",
        '''    assert(read_status(&s).diagnostics.admitted==3);
    assert(read_status(&s).diagnostics.status_requests>0);
    assert(read_status(&s).diagnostics.callbacks>=3);
    export_capture(&s,1,f);''')
    test.write_text(text,encoding="utf-8")
    binary=out/("owner.exe" if os.name=="nt" else "owner")
    run("owner compile",[args.zig,"cc",*flags,
        candidate/"components/app_network/network_csi.c", csi/"app_csi_probe.c",
        csi/"csi_s31.c",csi/"csi_json.c",runtime/"csi_diag.c",test,"-o",binary])
    previous=Path.cwd()
    os.chdir(out)
    try:
        run("owner lifecycle and diagnostic accounting",[binary,out/"simulated-owner.jsonl"])
    finally:
        os.chdir(previous)
    for name in ("simulated-owner","simulated-zero"):
        report=out/(name+"-diagnosis.json")
        if not report.exists():
            run(name+" diagnosis",["python",root/"tools/radio_review/diagnose_csi.py",
                out/(name+".jsonl"),"--output",report])

    # Compile and exercise the actual protocol branch with CSI enabled.
    test=out/"test_protocol.c"
    text=subprocess.check_output(["git","-C",str(source),"show",
        f"{base}:components/app_remote/host/test_protocol.c"]).decode()
    injection='''    init(&s,0); assert(pair(&s,0)==200);
    snprintf(frame,sizeof(frame),"csi-status %s %s %s",s.boot,s.token,s.client);
    assert(remote_core_request(&s,frame,strlen(frame),response,sizeof(response),1)==200);
    assert(strstr(response,"\\"rx_callbacks\\":4294967295"));
    assert(strstr(response,"\\"status_requests\\":4294967295"));
    assert(strlen(response)<REMOTE_RESPONSE_BYTES);
    puts(response);
'''
    idx=text.rfind("\n}")
    text=text[:idx]+"\n"+injection+text[idx:]
    test.write_text(text,encoding="utf-8")
    stub=out/"csi_protocol_stub.c"
    stub.write_text('''#include "app_network_csi.h"
#include "remote_internal.h"
#include <string.h>
void remote_os_lock(remote_os_t *s) {(void)s;}
void remote_os_unlock(remote_os_t *s) {(void)s;}
void app_network_csi_unlabel(app_network_handle_t s) {(void)s;}
size_t app_network_csi_chunk(app_network_handle_t s,uint32_t run,uint32_t cursor,
    const char boot[33],char *out,size_t size) {
    (void)s;(void)run;(void)cursor;(void)boot;(void)out;(void)size;return 0;
}
bool app_network_csi_request(app_network_handle_t s,app_network_csi_action_t a,
    uint32_t run,unsigned value,app_network_csi_status_t *v) {
    (void)s;(void)a;(void)run;(void)value; memset(v,0,sizeof(*v));
    v->reason="time-limit";v->available=v->exportable=true;v->state=APP_NETWORK_CSI_FROZEN;
    v->diagnostics.callbacks=v->diagnostics.admitted=v->diagnostics.status_requests=UINT32_MAX;
    return true;
}
''',encoding="utf-8")
    flags=["-std=c11","-O2","-UNDEBUG","-Wall","-Wextra","-Werror",
           "-DCONFIG_ESP_WIFI_CSI_ENABLED=1",
           "-I"+str(candidate/"components/app_network/include"),
           "-I"+str(runtime/"include")]
    for name in ("app_remote","app_radio_probe","app_motor_control","app_motor_safety",
                 "app_motor_output_gate","app_motor_drv8833","app_network","app_experience","app_time"):
        for folder in ("include","private"):
            path=source/"components"/name/folder
            if path.exists():
                flags.append("-I"+str(path))
    binary=out/("protocol.exe" if os.name=="nt" else "protocol")
    run("protocol compile",[args.zig,"cc",*flags,candidate/"components/app_remote/remote_protocol.c",
        source/"components/app_remote/remote_journal.c",
        source/"components/app_remote/remote_radio.c",
        source/"components/app_radio_probe/app_radio_probe.c",test,stub,"-o",binary])
    output=run("protocol legacy regressions and maximum counters",[binary])
    response=json.loads(output.strip().splitlines()[-1])
    assert response["csi"]["rx_callbacks"]==0xFFFFFFFF
    (out/"results.json").write_text(json.dumps(results,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
