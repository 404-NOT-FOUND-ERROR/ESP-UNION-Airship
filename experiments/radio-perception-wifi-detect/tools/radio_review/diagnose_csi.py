#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Explain a completed CSI export, including captures with zero raw frames."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location(
    "csi_diagnostic_analyzer", ROOT / "components/app_csi_probe/host/analyze_capture.py")
analyzer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(analyzer)
FIELDS = ("callbacks", "admitted", "gate_closed", "null_info", "rx_error",
          "empty_payload", "oversize", "min_length", "max_length",
          "format_zero", "format_other", "status_requests")


def validate_diagnostics(value):
    if value is None:
        return None
    if not isinstance(value, dict) or value.get("schema") != "airboat.csi.diag.v1":
        raise ValueError("unsupported CSI diagnostics schema")
    for field in FIELDS:
        n = value.get(field)
        if type(n) is not int or not 0 <= n <= 0xFFFFFFFF:
            raise ValueError(f"invalid diagnostics counter: {field}")
    if value["callbacks"] != value["admitted"] + value["gate_closed"]:
        raise ValueError("callback admission counters do not reconcile")
    if value["callbacks"] != value["null_info"] + value["format_zero"] + value["format_other"]:
        raise ValueError("callback format counters do not reconcile")
    for field in ("null_info", "rx_error", "empty_payload", "oversize"):
        if value[field] > value["callbacks"]:
            raise ValueError("diagnostic errors exceed callbacks")
    if value["min_length"] > value["max_length"]:
        raise ValueError("invalid payload length extrema")
    if (value["min_length"] == 0) != (value["max_length"] == 0):
        raise ValueError("only one payload length bound is zero")
    return value


def diagnose(source):
    source = Path(source)
    if source.stat().st_size > 64 * 1024 * 1024:
        raise ValueError("capture exceeds 64 MiB")
    before = hashlib.sha256(source.read_bytes()).hexdigest()
    quality = analyzer.analyze(source)
    with source.open(encoding="utf-8") as stream:
        header = json.loads(next(stream))
    end = quality["counters"]
    diag = validate_diagnostics(end.get("diagnostics"))
    after = hashlib.sha256(source.read_bytes()).hexdigest()
    if before != after:
        raise ValueError("input changed during diagnosis")
    findings = []
    if quality["frames"]:
        findings.append({"code": "frames-present", "text": "已保存 CSI 原始帧；下一步核对格式、包率和活动对照。"})
    elif end["source_drops"]:
        findings.append({"code": "source-filter", "text": "有输入被来源或信道过滤；核对本轮热点和原始帧来源。"})
    elif end["invalid_drops"]:
        findings.append({"code": "invalid-input", "text": "有输入被 RX 或载荷检查排除；核对错误、长度和接收格式。"})
    elif diag is None:
        findings.append({"code": "entry-unknown", "text": "文件完整、保存 0 帧；此版本缺少回调入口计数，需诊断候选定位。"})
    elif not diag["callbacks"]:
        text = ("网页请求已到主机，但没有 CSI 回调；比较接收配置及热点／固定路由器。"
                if diag["status_requests"] else
                "本轮没有 CSI 回调或可核对的网页请求；先验证下行流量。")
        findings.append({"code": "no-callback", "text": text})
    elif not diag["admitted"]:
        findings.append({"code": "admission-closed", "text": "驱动回调已到达，但本轮入口未开放；检查轮次和启停顺序。"})
    else:
        findings.append({"code": "offer-unknown", "text": "回调已进入本轮但没有保存帧；核对入口后处理和分项计数。"})
    if diag:
        for field, text in (
            ("rx_error", "存在 RX 错误。"),
            ("empty_payload", "存在空载荷。"),
            ("oversize", "存在超过 512 字节的载荷；先确认真实格式再调整上限。")):
            if diag[field]:
                findings.append({"code": field, "text": text})
    return {
        "schema": "airboat.csi.diagnosis.v1", "source": source.name,
        "sha256": before, "bytes": source.stat().st_size,
        "simulated": quality["simulated"], "firmware": header.get("firmware"),
        "frames": quality["frames"], "reason": end.get("reason"),
        "diagnostics": diag, "counters": end, "findings": findings,
        "layout_verified": quality["layout_verified"],
        "activity_inference": quality["activity_inference"],
    }


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.capture.resolve() == args.output.resolve():
        parser.error("input and output paths must differ")
    if args.output.exists():
        parser.error("output already exists; choose a new file")
    try:
        report = diagnose(args.capture)
        with args.output.open("x", encoding="utf-8") as stream:
            json.dump(report, stream, ensure_ascii=False, indent=2)
            stream.write("\n")
    except (OSError, ValueError, StopIteration) as error:
        parser.exit(1, f"CSI diagnosis failed: {error}\n")
    print(f"Validated {report['frames']} frames; simulated={report['simulated']}")
    for finding in report["findings"]:
        print(f"{finding['code']}: {finding['text']}")


if __name__ == "__main__":
    main()
