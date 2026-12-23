"""Run with python3 -B tests/tools/test_check_size.py from the checkout."""

from collections import Counter
import copy
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
from check_size import FAMILIES, PROGRAMS, audit, measure, parse_report, record, report


def sample_report():
    lines = [f"family {tag}  raw=120  stored=100  instructions=20  spelling={30 if tag == 'en' else 0}"
             for tag in FAMILIES]
    n = len(lines)
    lines += ["30 bytes in separate spelling weight streams",
              f"{100*n} stored family bytes, including {20*n} bytes in separate instruction streams"]
    return "\n".join(lines)


class BundleReport(unittest.TestCase):
    def test_siblings_count_once(self):
        rows = parse_report(sample_report())
        self.assertEqual(len(rows), len(FAMILIES))
        self.assertEqual(sum(r["weights"] for r in rows.values()), 30)
        self.assertEqual(rows["en"]["stored"], 100)

    def test_incomplete_or_inconsistent(self):
        text = sample_report()
        lines = text.splitlines()
        for bad in (text + "\n" + lines[0], "\n".join(lines[1:]), text + "\n" + lines[-1],
                    text.replace("stored=100", "stored=101", 1), text.replace("raw=120", "raw=99"),
                    text.replace("instructions=20", "instructions=101"),
                    text.replace("spelling=30", "spelling=15"), text.replace("family ", "family x"),
                    text.replace("stored=", "total="), text.replace("20  spelling", "21  spelling")):
            with self.subTest(report=bad[:50]), self.assertRaises(ValueError):
                parse_report(bad)

    def test_no_spelling_streams(self):
        text = sample_report().replace("spelling=30", "spelling=0")
        rows = parse_report(text.replace("30 bytes in separate spelling weight streams\n", ""))
        self.assertEqual(rows["en"]["weights"], 0)

    def test_missing_packs(self):
        with tempfile.TemporaryDirectory() as tmp, self.assertRaisesRegex(ValueError, "packs"):
            measure(Path(tmp))


class ProgramAccounting(unittest.TestCase):
    @patch("check_size.sections")
    @patch("check_size.outputs")
    def test_all_stages(self, outputs, sections):
        model = bytes(36) + struct.pack("<I", 21)
        sections.return_value = {key: (0, 0, model) for key in PROGRAMS}
        outputs.return_value = [("a", Counter(ordered=1, bytes=20)), ("b", Counter(ordered=1, bytes=1))]
        counts = audit("pack")
        self.assertEqual(counts, Counter(instructions=63, ordered=6, expanded=120))
        outputs.return_value = [("a", Counter(ordered=1, bytes=20))]
        with self.assertRaisesRegex(ValueError, "accounted"):
            audit("pack")
        outputs.return_value = [("a", Counter(trees=1, bytes=21))]
        with self.assertRaisesRegex(ValueError, "decision tree"):
            audit("pack")
        sections.return_value.pop("model/pitch")
        with self.assertRaisesRegex(ValueError, "lacks"):
            audit("pack")


class Tracking(unittest.TestCase):
    def setUp(self):
        self.rows = parse_report(sample_report())
        self.counts = sum(self.rows.values(), Counter())
        self.counts.update(library=2000, expanded=2500, instructions=1000, ordered=12)
        self.previous = record(self.counts, self.rows)

    def test_growth(self):
        for metric in ("library", "stored", "expanded", "instructions", "weights", "streams"):
            with self.subTest(metric=metric):
                current = self.counts + Counter({metric: 1})
                text, errors = report(current, self.rows, self.previous)
                self.assertEqual(bool(errors), metric not in ("weights", "streams"))
                self.assertIn("+1 |", text)

    def test_tradeoff(self):
        self.rows["ja"]["stored"] += 1
        self.rows["zh"]["stored"] -= 1
        text, failures = report(self.counts, self.rows, self.previous)
        self.assertFalse(failures)
        self.assertIn("| ja | 101 | +1 |", text)
        self.assertIn("| zh | 99 | -1 |", text)

    def test_invalid_baseline(self):
        for key, value in (("expanded", "500"), ("weights", -1), ("stored", 10), ("library", True)):
            bad = copy.deepcopy(self.previous)
            bad["bytes"][key] = value
            with self.assertRaises(ValueError):
                report(self.counts, self.rows, bad)


if __name__ == "__main__":
    unittest.main()
