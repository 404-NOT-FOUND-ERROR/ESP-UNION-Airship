"""Check the fixed PICO model's coverage when ESP-SR strips ESP-DL kernels."""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import re

APP = Path(__file__).resolve().parents[2]
MODEL_SHA256 = "0bc5326cab0f004c9525a2e3e83899b3e7a68796debb2d21c13935329b8006cc"
MODEL_OPS = {"Concat", "Conv", "GlobalAveragePool", "Mul", "Resize", "Sigmoid"}


def requirements(path: Path) -> dict[str, set[str]]:
    result: dict[str, set[str]] = {"ops": set(), "kernels": set()}
    section = ""
    for line in path.read_text("utf-8").splitlines():
        line = line.split("#", 1)[0].strip()
        if line in ("ops:", "kernels:"):
            section = line[:-1]
        elif line.startswith("- ") and section:
            result[section].add(line[2:].strip())
    return result


def check(espdl: Path, manifest: Path, build: Path | None = None) -> tuple[int, int]:
    model = espdl.parent / "models/pedestrian_detect/models/p4/pedestrian_detect_pico_s8_v1.espdl"
    if hashlib.sha256(model.read_bytes()).hexdigest() != MODEL_SHA256:
        raise ValueError("PICO model changed; audit its operator and kernel requirements")
    expected_kernels = set(re.findall(
        r"^\s+- (dl_esp32p4_s8_\w+)\s*$", (espdl / "spec/kernels.yml").read_text("utf-8"), re.M))
    if not expected_kernels:
        raise ValueError("S31/P4 S8 kernel specification is empty")
    req = requirements(manifest)
    for label, expected in (("ops", MODEL_OPS), ("kernels", expected_kernels)):
        missing = expected - req[label]
        if missing:
            raise ValueError(f"Visual manifest missing {label}: {', '.join(sorted(missing))}")
    if build is not None:
        header = (build / "esp-idf/esp-dl/dl_compile_config.h").read_text("utf-8")
        enabled = set(re.findall(r"^#define (\w+) 1$", header, re.M))
        expected = {f"DL_OP_{op}" for op in MODEL_OPS}
        expected |= {f"DL_KERNEL_{kernel.upper()}" for kernel in expected_kernels}
        if "DL_COMPILE_ALL" not in enabled and expected - enabled:
            raise ValueError("Effective ESP-DL configuration omits visual requirements: "
                             + ", ".join(sorted(expected - enabled)))
    return len(MODEL_OPS), len(expected_kernels)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--espdl-dir", type=Path, default=APP.parents[3] /
                        "research/concept/20261109-person-follow-p0/esp-dl-512ed0b/esp-dl")
    parser.add_argument("--manifest", type=Path, default=APP /
                        "components/app_person_detect/model.compile_req.yml")
    parser.add_argument("--build-dir", type=Path)
    args = parser.parse_args()
    ops, kernels = check(args.espdl_dir, args.manifest, args.build_dir)
    print(f"Visual requirements: {ops} operators, {kernels} target S8 kernels covered"
          + ("; effective build checked" if args.build_dir else ""))


if __name__ == "__main__":
    main()
