#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare recorded N1 trends against labeled intervals without fitting a detector."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import statistics
import tempfile

from hotspot import LABELS, analyze


def describe(values):
    if not values:
        return None
    return {"count": len(values), "min": min(values), "median": statistics.median(values),
            "max": max(values)}


def evaluate(report, trims=(0, 1, 2, 3)):
    """Trim only scoring intervals; leave original filter state and signals untouched."""
    trims = tuple(trims)
    if not trims or any(not math.isfinite(t) or t < 0 for t in trims):
        raise ValueError("trims must be finite nonnegative seconds")
    result = []
    for trim in trims:
        intervals, groups = [], {}
        for interval in report["intervals"]:
            label = interval["label"]
            rows = report["points"][interval["first_index"]:interval["last_index"] + 1]
            kept = [p for p in rows if p["eligible"] and
                    interval["start_s"] + trim <= p["t"] <= interval["end_s"] - trim]
            weak = [p for p in kept if p["recorded_trend"] == 2]
            strong = [p for p in kept if p["recorded_trend"] == 3]
            expected = weak if label == 2 else strong if label == 3 else []
            group = groups.setdefault(str(label), {"label_name": LABELS[label], "intervals": 0,
                "scorable": 0, "excluded": 0, "any_weakening": 0, "any_strengthening": 0,
                "both_directions": 0, "expected_seen": 0, "opposite_seen": 0,
                "expected_first_observation_s": []})
            group["intervals"] += 1
            group["scorable"] += bool(kept)
            group["excluded"] += not kept
            group["any_weakening"] += bool(weak)
            group["any_strengthening"] += bool(strong)
            group["both_directions"] += bool(weak and strong)
            group["expected_seen"] += bool(expected)
            group["opposite_seen"] += bool(strong if label == 2 else weak if label == 3 else [])
            first = round(expected[0]["t"] - interval["start_s"], 6) if expected else None
            if first is not None:
                group["expected_first_observation_s"].append(first)
            intervals.append({"label": label, "label_name": LABELS[label],
                "distance_mm": interval["distance_mm"], "start_s": interval["start_s"],
                "end_s": interval["end_s"], "original_count": len(rows), "kept_count": len(kept),
                "rssi_dbm": describe([p["value"] for p in kept]),
                "any_weakening": bool(weak), "any_strengthening": bool(strong),
                "expected_first_observation_s": first})
        result.append({"trim_each_edge_s": trim, "groups": groups, "intervals": intervals})
    return {"source": report["source"], "simulated": report["simulated"],
            "summary": report["summary"], "replay": report["replay"],
            "recorded_trend_counts": dict(Counter(str(p["recorded_trend"]) for p in report["points"])),
            "sensitivity": result}


def build(captures, trims=(0, 1, 2, 3)):
    captures = list(captures)
    if not 1 <= len(captures) <= 16:
        raise ValueError("provide 1..16 N1 capture files")
    reports, seen = [], set()
    for path in captures:
        report = analyze(path)
        if report["identity"] in seen:
            raise ValueError("duplicate capture identity")
        seen.add(report["identity"])
        reports.append(evaluate(report, trims))
    return {"schema": "radio-lab.n1-evaluation.v1", "method": {
        "profile": "recorded trend; no parameter fitting or signal editing",
        "unit": "label interval with at least one eligible retained sample",
        "expected": {"2": "weakening", "3": "strengthening"},
        "controls": "report any trend in labeled turn/pocket/occlusion; not a product event",
        "trimming": "exclude both interval edges for scoring only; keep firmware filter history",
        "timing": "first retained expected observation from label start, not known physical onset",
        "touches": "label boundaries are proxies; exact touch times are not recorded",
        "quiet": "label 0 is unknown, never a stationary negative",
        "privacy": "source names and hashes retained; boot/BSSID and raw samples omitted"},
        "totals": {"captures": len(reports), "records": sum(r["summary"]["records"] for r in reports),
                   "duration_s": round(sum(r["summary"]["duration_s"] for r in reports), 6)},
        "captures": reports}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", nargs="+", type=Path)
    parser.add_argument("--out", required=True, type=Path, help="New result directory")
    args = parser.parse_args()
    try:
        if args.out.exists() or not args.out.parent.is_dir():
            raise ValueError("choose a new output directory under an existing parent")
        report = build(args.captures)
        with tempfile.TemporaryDirectory(prefix=".n1-evaluation-", dir=args.out.parent) as temp:
            work = Path(temp) / "result"
            work.mkdir()
            (work / "evaluation.json").write_text(
                json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False) + "\n", encoding="utf-8")
            work.rename(args.out)
    except (ValueError, TypeError, KeyError, OSError) as error:
        parser.exit(1, f"N1 evaluation failed: {error}\n")
    print(f"Created {args.out / 'evaluation.json'} ({report['totals']['captures']} captures)")


if __name__ == "__main__":
    main()
