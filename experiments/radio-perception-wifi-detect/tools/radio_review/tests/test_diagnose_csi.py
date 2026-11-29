# SPDX-License-Identifier: MIT
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location("diagnose", ROOT / "tools/radio_review/diagnose_csi.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class DiagnosisTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.path = Path(self.temp.name) / "capture.jsonl"
        rows = [json.loads(line) for line in (ROOT / "fixtures/simulated-capture.jsonl").read_text().splitlines()]
        self.head, self.end = rows[0], rows[-1]
        for key in self.end:
            if key != "schema":
                self.end[key] = 0
        self.diag = dict.fromkeys(module.FIELDS, 0)
        self.diag["schema"] = "airboat.csi.diag.v1"

    def tearDown(self):
        self.temp.cleanup()

    def run_capture(self, diag=True):
        if diag:
            self.end["diagnostics"] = self.diag
        self.path.write_text(json.dumps(self.head) + "\n" + json.dumps(self.end) + "\n")
        return module.diagnose(self.path)

    def test_old_zero_keeps_uncertainty(self):
        self.assertEqual(self.run_capture(False)["findings"][0]["code"], "entry-unknown")

    def test_no_callback_with_requests(self):
        self.diag["status_requests"] = 8
        self.assertEqual(self.run_capture()["findings"][0]["code"], "no-callback")

    def test_closed_gate(self):
        self.diag.update(callbacks=3, gate_closed=3, format_zero=3, min_length=128, max_length=128)
        self.assertEqual(self.run_capture()["findings"][0]["code"], "admission-closed")

    def test_source_rejection(self):
        self.end["source_drops"] = 4
        self.assertEqual(self.run_capture(False)["findings"][0]["code"], "source-filter")

    def test_oversized_payload(self):
        self.end["invalid_drops"] = 1
        self.diag.update(callbacks=1, admitted=1, format_other=1, oversize=1,
                         min_length=640, max_length=640)
        self.assertIn("oversize", [item["code"] for item in self.run_capture()["findings"]])

    def test_admission_mismatch(self):
        self.diag["callbacks"] = 1
        with self.assertRaisesRegex(ValueError, "admission"):
            self.run_capture()

    def test_boolean_counter_rejected(self):
        self.diag["status_requests"] = True
        with self.assertRaisesRegex(ValueError, "counter"):
            self.run_capture()

    def test_format_mismatch(self):
        self.diag.update(callbacks=1, admitted=1)
        with self.assertRaisesRegex(ValueError, "format"):
            self.run_capture()

    def test_bad_length_range(self):
        self.diag.update(min_length=500, max_length=128)
        with self.assertRaisesRegex(ValueError, "length"):
            self.run_capture()

    def test_real_capture_and_input_unchanged(self):
        self.head["simulated"] = False
        report = self.run_capture()
        self.assertFalse(report["simulated"])
        self.assertFalse(report["layout_verified"])
        self.assertEqual(report["sha256"], module.hashlib.sha256(self.path.read_bytes()).hexdigest())

    def test_truncated_capture(self):
        self.path.write_text(json.dumps(self.head) + "\n")
        with self.assertRaisesRegex(ValueError, "incomplete"):
            module.diagnose(self.path)

    def test_raw_frames(self):
        report = module.diagnose(ROOT / "fixtures/simulated-capture.jsonl")
        self.assertEqual(report["frames"], 120)
        self.assertEqual(report["findings"][0]["code"], "frames-present")


if __name__ == "__main__":
    unittest.main()
