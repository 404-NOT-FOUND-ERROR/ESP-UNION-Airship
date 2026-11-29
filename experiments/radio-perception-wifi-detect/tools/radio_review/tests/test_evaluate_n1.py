#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check event denominators and edge sensitivity without changing filter history."""
import copy
import math
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from evaluate_n1 import build, evaluate
from common import transitions


def report_for(labels, trends):
    points = [{"t": float(i), "eligible": True, "label": label, "distance_mm": 0,
               "segment": 1, "value": -40, "recorded_trend": trend}
              for i, (label, trend) in enumerate(zip(labels, trends))]
    return {"points": points, "intervals": transitions(points),
            "source": {"name": "synthetic.json", "sha256": "0" * 64},
            "simulated": True, "summary": {"records": len(points), "duration_s": points[-1]["t"]},
            "identity": "private-boot / run 1", "replay": {"mismatches": 0}}


class EvaluateTests(unittest.TestCase):
    def test_one_trial_per_interval_not_per_hit(self):
        r = evaluate(report_for([2] * 6 + [1], [0, 2, 2, 2, 3, 0, 0]), (0,))
        group = r["sensitivity"][0]["groups"]["2"]
        self.assertEqual((group["intervals"], group["any_weakening"], group["both_directions"]), (1, 1, 1))
        self.assertEqual(group["expected_first_observation_s"], [1.0])

    def test_trim_is_score_only_and_preserves_raw_report(self):
        source = report_for([2] * 7 + [1], [2, 2, 0, 0, 0, 0, 0, 0])
        saved = copy.deepcopy(source)
        result = evaluate(source, (0, 2))
        self.assertEqual(result["sensitivity"][0]["groups"]["2"]["expected_seen"], 1)
        self.assertEqual(result["sensitivity"][1]["groups"]["2"]["expected_seen"], 0)
        self.assertEqual(source, saved)

    def test_short_interval_is_excluded_not_a_miss(self):
        group = evaluate(report_for([4, 4, 1], [2, 0, 0]), (2,))["sensitivity"][0]["groups"]["4"]
        self.assertEqual((group["scorable"], group["excluded"], group["intervals"]), (0, 1, 1))

    def test_control_weakness_is_not_expected_movement(self):
        group = evaluate(report_for([6] * 3, [0, 2, 2]), (0,))["sensitivity"][0]["groups"]["6"]
        self.assertEqual(group["any_weakening"], 1)
        self.assertEqual(group["expected_seen"], 0)

    def test_unknown_not_pooled_with_stationary(self):
        groups = evaluate(report_for([0, 0, 1, 1], [2, 2, 0, 0]), (0,))["sensitivity"][0]["groups"]
        self.assertEqual(groups["0"]["any_weakening"], 1)
        self.assertEqual(groups["1"]["any_weakening"], 0)

    def test_last_sample_is_counted(self):
        interval = evaluate(report_for([3, 3, 3], [0, 0, 3]), (0,))["sensitivity"][0]["intervals"][0]
        self.assertEqual(interval["kept_count"], 3)
        self.assertTrue(interval["any_strengthening"])

    def test_invalid_trim_rejected(self):
        for value in (-1, math.inf, math.nan):
            with self.assertRaises(ValueError):
                evaluate(report_for([1], [0]), (value,))

    def test_duplicate_identity_and_capture_count_rejected(self):
        with patch("evaluate_n1.analyze", return_value=report_for([1], [0])):
            with self.assertRaisesRegex(ValueError, "duplicate"):
                build(["a", "b"])
        for files in ([], ["a"] * 17):
            with self.assertRaisesRegex(ValueError, "1..16"):
                build(files)

    def test_private_identifiers_are_not_in_output(self):
        with patch("evaluate_n1.analyze", return_value=report_for([1], [0])):
            result = build(["a"])
        self.assertNotIn("private-boot", str(result))


if __name__ == "__main__":
    unittest.main()
