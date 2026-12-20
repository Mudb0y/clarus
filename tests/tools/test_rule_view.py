"""Run with python3 -B tests/tools/test_rule_view.py from the checkout."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/dev"))
from rule_view import ACOUSTICS, acoustic_sources, level_edit, level_names, source_view


class AcousticViewer(unittest.TestCase):
    def test_inventory(self):
        layouts = list((ROOT / "lang").glob("*/data/targets.layout"))
        self.assertEqual(len(layouts), 15)
        outputs = 0
        for layout in layouts:
            with self.subTest(layout=layout):
                sources = acoustic_sources(layout.parent)
                self.assertEqual({name for name in sources if not name.endswith(".voice")}, set(ACOUSTICS))
                self.assertEqual(len(ACOUSTICS), 27)
                for track, path in sources.items():
                    self.assertTrue(path.is_file())
                    if track.endswith(".voice"):
                        self.assertEqual(path.name, "targets.rules")
                outputs += len(sources)
        self.assertEqual(outputs, 648)

    def test_spectrum(self):
        lines = [
            "frication A1F A2F",
            "level velar    0dB  65dB",
            "otherwise -> burst velar",
            "frication A3F A4F",
            "level velar    5dB  10dB",
            "otherwise -> burst velar",
        ]
        before = lines.copy()
        level_edit(lines, "A2F", "velar=35dB")
        self.assertEqual(lines[1], "level velar    0dB  35dB")
        self.assertEqual(lines[2:], before[2:])
        self.assertEqual(level_names(lines, "A2F")[1], {3: {"velar"}})
        self.assertEqual(level_names(lines, "A4F")[1], {6: {"velar"}})

    def test_linked_levels(self):
        lines = [
            "frication AF",
            "level hiss 70dB",
            "level final-hiss hiss-3dB",
            "level after-t final-hiss-2dB",
            "level other 44dB",
            "within sound=s",
            "  when after=t -> peak after-t at A+1",
            "end",
        ]
        output = StringIO()
        with redirect_stdout(output):
            source_view(lines, {7}, ROOT / "lang/engb/data", "AF")
        for i in (0, 1, 2, 3, 5, 6):
            self.assertIn(lines[i], output.getvalue())
        self.assertNotIn(lines[4], output.getvalue())
        with self.assertRaisesRegex(ValueError, "source of"):
            level_edit(lines, "AF", "after-t=45dB")

    def test_glottal_columns(self):
        lines = ["glottal DI OQ", "level modal 0 56", "level catch 100 third(modal)", "level open - 56"]
        self.assertEqual(level_names(lines, "OQ")[1], {3: {"modal"}})
        self.assertEqual(level_names(lines, "DI")[1], {})
        level_edit(lines, "DI", "catch=80")
        self.assertEqual(lines[2], "level catch 80 third(modal)")
        for track, edit in (("DI", "open=25"), ("OQ", "catch=48"), ("DI", "modal=101"), ("OQ", "modal=48dB")):
            with self.subTest(edit=edit), self.assertRaises(ValueError):
                level_edit(lines, track, edit)

    def test_decibels(self):
        for heading, track in (("excitation", "AV"), ("excitation", "AH"), ("tilt", "TL")):
            lines = [f"{heading} {track}", "level high 65dB", "otherwise -> high-5dB A R"]
            self.assertEqual(level_names(lines, track)[1], {3: {"high"}})
            for edit in ("high=60", "high=101dB", "high=50dB\nlevel other 15dB", "missing=65dB"):
                with self.subTest(edit=edit), self.assertRaises(ValueError):
                    level_edit(lines, track, edit)
            level_edit(lines, track, "high=60dB")
            self.assertEqual(lines[1], "level high 60dB")


if __name__ == "__main__":
    unittest.main()
