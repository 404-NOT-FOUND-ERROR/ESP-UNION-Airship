#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compile new CSI objects with the pinned S31 compiler and an existing IDF database.

This is a translation-unit check, not a firmware build/link. Existing build files
are read only. No IDF configuration, Wi-Fi lifecycle or device is changed.
"""
import argparse
import ctypes
import hashlib
import json
import subprocess
from pathlib import Path

PINNED_SDK = "7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe"


def split_windows(command):
    count = ctypes.c_int()
    function = ctypes.windll.shell32.CommandLineToArgvW
    function.argtypes = [ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_int)]
    function.restype = ctypes.POINTER(ctypes.c_wchar_p)
    pointer = function(command, ctypes.byref(count))
    if not pointer:
        raise OSError("CommandLineToArgvW failed")
    try:
        return [pointer[i] for i in range(count.value)]
    finally:
        ctypes.windll.kernel32.LocalFree.argtypes = [ctypes.c_void_p]
        ctypes.windll.kernel32.LocalFree(pointer)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--database", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    component = Path(__file__).resolve().parents[1]
    workspace = component.parents[3]
    sdk = workspace / ".tools/esp-idf-airboat-complete"
    actual = subprocess.check_output(["git", "-C", str(sdk), "rev-parse", "HEAD"], text=True).strip()
    if actual != PINNED_SDK:
        raise RuntimeError("Pinned SDK mismatch")
    rows = json.loads(args.database.read_text(encoding="utf-8"))
    row = next(item for item in rows if item["file"].endswith("network_link.c"))
    command = split_windows(row["command"])
    if not Path(command[0]).is_file():
        raise RuntimeError("S31 compiler missing")
    flags = []
    index = 1
    while index < len(command):
        part = command[index]
        if part in ("-o", "-c", "-MF", "-MT", "-MQ"):
            index += 2
            continue
        flags.append(part)
        index += 1
    args.output.mkdir(parents=True, exist_ok=True)
    report = {"scope": "S31 translation units only; no firmware link/install", "sdk_commit": actual,
              "database": str(args.database.resolve()), "target": "esp32s31", "objects": []}
    with (args.output / "target-compile.log").open("w", encoding="utf-8") as log:
        for name in ("app_csi_probe.c", "csi_json.c", "csi_s31.c"):
            source, output = component / name, args.output / (name + ".obj")
            cmd = [command[0], f"-I{component / 'include'}", *flags, "-Werror", "-Wextra",
                   "-fstack-usage", "-o", str(output.resolve()), "-c", str(source)]
            result = subprocess.run(cmd, cwd=row["directory"], stdout=log, stderr=log, check=False)
            if result.returncode:
                raise RuntimeError(f"{name} target compilation failed; see {log.name}")
            report["objects"].append({"source": name, "bytes": output.stat().st_size,
                                      "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
                                      "object_sha256": hashlib.sha256(output.read_bytes()).hexdigest()})
    (args.output / "target-compile.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print("S31 object compilation: 3/3 passed; firmware link and device validation pending")


if __name__ == "__main__":
    main()
