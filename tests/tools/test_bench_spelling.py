"""Run with python3 -B tests/tools/test_bench_spelling.py from the checkout."""

from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
from bench_spelling import Reading, distance, isolated, sample_words, score


class SpellingEvaluation(unittest.TestCase):
    def test_partitions_follow_the_spelling(self):
        words = [f"word{i}" for i in range(500)]
        training = sample_words(words, "development")
        testing = sample_words(words, "evaluation")
        self.assertTrue(training and testing)
        self.assertTrue(set(training).isdisjoint(testing))
        self.assertEqual(testing, sample_words(reversed(words), "evaluation"))
        self.assertEqual(training[:10], sample_words(words, "development", 10))
        self.assertEqual(set(words), set(sample_words(words, "all")))

    def test_phones_stress_and_syllables(self):
        words = ["sincerity", "convert", "read", "here"]
        entries = {"sincerity": [".0sXn.1sE.0rx.0ti"], "convert": [".1kan.2vRt"],
                   "read": [".1rid", ".1rEd"], "here": [".1hIx"]}
        rows = [(Reading.parse(p), False) for p in (".0sXn.1sEr.0x.0ti", ".0kan.1vRt", ".1rEd", ".1hIx")]
        result = score(words, entries, rows)
        self.assertEqual(result.exact, 2)
        self.assertEqual(result.phones, 4)
        self.assertEqual(result.syllables, 3)
        self.assertEqual(result.stress, 3)
        self.assertEqual(result.errors, 0)
        self.assertEqual(result.spelled, 0)

    def test_distance_and_variant_choice(self):
        self.assertEqual(distance("bUk", "bUks"), 1)
        self.assertEqual(distance("rId", "rid"), 1)
        self.assertEqual(distance("kAr", ""), 3)
        got = score(["a"], {"a": [".1kAts", ".1ke"]}, [(Reading.parse(".1e"), True)])
        self.assertEqual(got.errors, 1)
        self.assertEqual(got.reference_length, 2)
        self.assertEqual(got.spelled, 1)

    @patch("bench_spelling.subprocess.check_output")
    def test_probe_contract(self, command):
        command.return_value = b"0\t.1kAt\nticks\t25\t1000\n"
        rows, elapsed = isolated("probe", "en-US", ["cat"])
        self.assertEqual(elapsed, 0.025)
        self.assertEqual(rows[0], (Reading.parse(".1kAt"), False))
        for bad in (b"", b"0\t.1kAt\n", b"2\t.1kAt\nticks\t25\t1000\n",
                    b"0\t.1kAt\nticks\t25\t0\n", b"0\tkAt\nticks\t25\t1000\n"):
            command.return_value = bad
            with self.assertRaises(ValueError):
                isolated("probe", "en-US", ["cat"])


if __name__ == "__main__":
    unittest.main()
