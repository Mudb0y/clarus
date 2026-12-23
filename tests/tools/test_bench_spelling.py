"""Run with python3 -B tests/tools/test_bench_spelling.py from the checkout."""

import os
from pathlib import Path
import tempfile
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
from bench_spelling import Reading, distance, isolated, overlap, sample_words, score, short_spellings, usage
from compare_spellings import build, read
from compile_spelling import LETTERS, RULES, compile_rules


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

    def test_short_spellings(self):
        stems = short_spellings()
        self.assertEqual(len(set(stems)), 17 * 5 * 13)
        self.assertEqual(len(stems), len(set(stems)))
        self.assertIn("bit", stems)
        self.assertIn("nok", stems)

    def test_identical_and_exact_are_independent(self):
        reference = {"read": [".1rid", ".1rEd"], "cat": [".1kAt"], "cab": [".1kAb"],
                     "cap": [".1kAp"], "bat": [".1bAt"]}
        def rows(*forms):
            return [(Reading.parse(form), False) for form in forms]
        a = rows(".1rid", ".1kAt", ".1kAb", ".1kAn", ".1bEd")
        b = rows(".1rEd", ".1kAt", ".1kAd", ".1kAp", ".1bEd")
        self.assertEqual(overlap(list(reference), reference, a, b), (2, 2, 1, 1, 1))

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

    @patch("builtins.print")
    @patch("bench_spelling.samples", return_value=[("en-US", "cases", ["word"])])
    @patch("bench_spelling.read")
    def test_usage_rejects_unrelated_changes(self, read, samples, quiet):
        for count, other in [(0, 0), (1, 0), (2, 1)]:
            read.side_effect = [[(count, b"a")], [(other, b"b")]]
            with self.assertRaises(ValueError):
                usage("original", "candidate")


class SpellingCompiler(unittest.TestCase):
    defaults = "\n".join(f"[{c}] k" for c in LETTERS)

    def test_rules(self):
        data = compile_rules(RULES.read_text(encoding="ascii"))
        self.assertIn("struct grapheme steps[]", data)
        self.assertEqual(data, compile_rules(RULES.read_text(encoding="ascii")))

    def test_invalid_programs(self):
        for rule in ("Q[a] V", "[aa] $$", "[aa] a/k", "[xx] k i", "[xx] @", "[ee] x//x",
                     "a^b[c] d", "X abb\nX ee", "!one p0t", "!one 1z", "!a a1a\n!a a1a",
                     "^[kn] n\n^[kn] k", "[a] i\n[aa] i", "^[tr] tr weak",
                     "weak", "[an] A weak", "[eer] Ir tonic", "!cat k1At secondary"):
            with self.subTest(rule=rule), self.assertRaises(ValueError):
                compile_rules(rule + "\n" + self.defaults)
        with self.assertRaisesRegex(ValueError, "no default"):
            compile_rules("[xyz] z")

    def test_contexts(self):
        source = "F eiy\n^a[cc]F ks\n[mb]$ m\n[u]e$ u yu\n[r]V r\n"
        with self.assertRaisesRegex(ValueError, "undefined"):
            compile_rules(source + self.defaults)
        compile_rules("V aeiou\n" + source + self.defaults)


@unittest.skipUnless(os.environ.get("CLARUS_PREFIX"), "set CLARUS_PREFIX to a native install")
class SpellingProbe(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.probe = build(Path(os.environ["CLARUS_PREFIX"]), Path(tmp.name) / "probe", trial=True)

    def verify(self, tag, examples):
        rows, _ = isolated(self.probe, tag, list(examples))
        self.assertEqual([(r.marked, spelled) for r, spelled in rows],
                         [(expected, False) for expected in examples.values()])

    def test_stems(self):
        common = {"might": ".1mYt", "cheap": ".1Cip", "knife": ".1nYf", "wring": ".1rIG",
                  "book": ".1bUk", "once": ".1wHns", "first": ".1fRst", "write": ".1rYt"}
        self.verify("en-US", dict(common, grass=".1grAs", butter=".1bH.0tR", little=".1lI.0txl",
                                  car=".1kar", dare=".1dEr", clock=".1klak"))
        self.verify("en-GB", dict(common, grass=".1gras", butter=".1bH.0tx", little=".1lI.0tL",
                                  car=".1ka", dare=".1dEx", clock=".1kl@k"))

    def test_letter_fallback(self):
        rows, _ = isolated(self.probe, "en-US", ["sss"])
        self.assertTrue(rows[0][1])

    def test_endings(self):
        common = {"cats": ".1kAts", "pigs": ".1pIgz", "voices": ".1vO.0sXz",
                  "walked": ".1wckt", "played": ".1pled", "needed": ".1ni.0dXd",
                  "happiness": ".1hA.0pi.0nxs", "tried": ".1trYd", "hoping": ".1ho.0pXG",
                  "ringing": ".1rIG.0XG", "wagging": ".1wA.0gXG", "magic": ".1mA.0JXk",
                  "gravitation": ".2grA.0vX.1te.0Sxn"}
        self.verify("en-US", dict(common, faster=".1fA.0stR", magical=".1mA.0JX.0kxl"))
        self.verify("en-GB", dict(common, faster=".1fa.0stx", magical=".1mA.0JX.0kL"))

    def test_citation_and_spoken_vowels(self):
        self.verify("en-US", {"smeshing": ".1smE.0SXG"})
        (calls, spoken), = read(self.probe, "en-US", ["smeshing"])
        self.assertEqual(calls, 1)
        self.assertIn(b".1smE.0SIG", spoken)

    def test_primary_secondary_and_reduced_prefixes(self):
        common = {"unhappy": ".0xn.1hA.0pi", "invent": ".2In.1vEnt", "rent": ".1rEnt",
                  "station": ".1ste.0Sxn", "nation": ".1ne.0Sxn", "motion": ".1mo.0Sxn",
                  "playhouse": ".1ple.2hWs", "about": ".0x.1bWt", "agreed": ".0x.1grid"}
        self.verify("en-US", dict(common, support=".0sx.1pcrt", mailbox=".1mel.2baks", tune=".1tun",
                                  information=".2In.0fR.1me.0Sxn"))
        self.verify("en-GB", dict(common, support=".0sx.1pct", mailbox=".1mel.2b@ks", tune=".1tyun",
                                  information=".2In.0fx.1me.0Sxn"))


if __name__ == "__main__":
    unittest.main()
