#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile isolated S31 translation units using a frozen build database."""
import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import subprocess

PIN="7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe"


def argv_windows(command):
    shell=ctypes.windll.shell32
    shell.CommandLineToArgvW.argtypes=[wintypes.LPCWSTR,ctypes.POINTER(ctypes.c_int)]
    shell.CommandLineToArgvW.restype=ctypes.POINTER(wintypes.LPWSTR)
    count=ctypes.c_int()
    result=shell.CommandLineToArgvW(command,ctypes.byref(count))
    if not result:
        raise ValueError("cannot parse compilation command")
    args=[result[i] for i in range(count.value)]
    ctypes.windll.kernel32.LocalFree.argtypes=[ctypes.c_void_p]
    ctypes.windll.kernel32.LocalFree(result)
    return args


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source",type=Path,required=True)
    parser.add_argument("--candidate",type=Path,required=True)
    parser.add_argument("--sdk",type=Path,required=True)
    args=parser.parse_args()
    source=args.source.resolve(); candidate=args.candidate.resolve(); sdk=args.sdk.resolve()
    root=Path(__file__).resolve().parents[2]
    if subprocess.check_output(["git","-C",str(sdk),"rev-parse","HEAD"],text=True).strip()!=PIN:
        raise ValueError("SDK pin mismatch")
    database=source/"build/compile_commands.json"
    raw=database.read_bytes()
    entries=json.loads(raw)
    out=candidate/"s31"
    out.mkdir(exist_ok=True)
    (out/"database.json").write_bytes(raw)
    config=(source/"build/config/sdkconfig.h").read_bytes()
    (out/"sdkconfig.h").write_bytes(config)
    units=[candidate/"components/app_network/network_csi.c",
           candidate/"components/app_remote/remote_protocol.c",
           root/"components/app_csi_runtime/csi_diag.c",
           root/"components/app_csi_runtime/csi_dock.c",
           root/"components/app_csi_runtime/csi_traffic.c",
           root/"components/app_csi_probe/csi_s31.c"]
    env=dict(os.environ)
    env["TEMP"]=str(out);env["TMP"]=str(out)
    results=[]
    for unit in units:
        suffix=("components/app_remote/remote_protocol.c" if unit.name=="remote_protocol.c"
                else "components/app_network/network_csi.c")
        entry=next(row for row in entries if row["file"].replace("\\","/").endswith(suffix))
        args0=argv_windows(entry["command"]); compiler=args0[0]
        flags=[]; skip=False
        for arg in args0[1:]:
            if skip:
                skip=False;continue
            if arg in ("-o","-c","-MF","-MT","-MQ"):
                skip=True;continue
            if arg in ("-MD","-MMD","-MP"):
                continue
            flags.append(arg)
        flags=["-I"+str(out),"-I"+str(candidate/"components/app_network/include"),
               "-I"+str(root/"components/app_csi_runtime/include"),
               "-I"+str(root/"components/app_csi_probe/include"),
               "-DCONFIG_ESP_WIFI_CSI_ENABLED=1",*flags,"-fstack-usage","-Werror"]
        output=out/(unit.stem+".obj")
        proc=subprocess.run([compiler,*flags,"-o",str(output),"-c",str(unit)],
                            cwd=entry["directory"],env=env,capture_output=True,text=True,
                            encoding="utf-8",errors="replace")
        results.append({"source":str(unit),"sha256":hashlib.sha256(unit.read_bytes()).hexdigest(),
                        "exit_code":proc.returncode,"stdout":proc.stdout,"stderr":proc.stderr,
                        "bytes":output.stat().st_size if output.exists() else 0})
        (out/"result.json").write_text(json.dumps({
            "scope":"translation units only; no full link or device operation",
            "sdk_commit":PIN,"database_sha256":hashlib.sha256(raw).hexdigest(),
            "sdkconfig_sha256":hashlib.sha256(config).hexdigest(),"checks":results
        },indent=2)+"\n",encoding="utf-8")
        if proc.returncode:
            raise RuntimeError(unit.name+":\n"+proc.stdout+proc.stderr)
        print(unit.name+": PASS")


if __name__=="__main__":
    main()
