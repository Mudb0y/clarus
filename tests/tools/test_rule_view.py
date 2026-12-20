"""Run with python3 -B tests/tools/test_rule_view.py from the checkout."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/dev"))
from rule_view import ACOUSTICS, acoustic_sources, level_edit, level_names, source_view
from spoken import read_segments, trace


class SpokenViewer(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name)
        self.layout = base / "timing.layout"
        self.layout.write_text("uses local lead int\nuses dur cls cat class\n", encoding="ascii")
        acoustic = base / "targets.layout"
        acoustic.write_text("uses local lead int\n", encoding="ascii")
        self.plan = base / "plan"
        self.plan.write_text(
            "utt\tstretch\tseg\tsound\tstart_ms\tdur_ms\tlead_ms\tsyll\n"
            "1\t0\t0\ta\t0\t70\t0\t0\n"
            "1\t0\t1\ti\t70\t50\t15\t0\n"
            "1\t0\t2\t_\t120\t90\t10\t-\n"
            "1\t1\t3\ta\t0\t50\t0\t0\n", encoding="ascii")
        self.features = base / "features"
        self.features.write_text(
            "#\tlocal\tutt\tstretch\titem\tlead\tsnd\n"
            "#\tdur\tutt\tstretch\titem\tcls\n"
            "local\t1\t0\t1\t-1\t5\n"
            "local\t1\t0\t1\t-2\t5\n"
            "dur\t1\t0\t1\t1\n"
            "dur\t1\t0\t0\t1\n"
            "anchors\t1\t0\t1\t0\n"
            "local\t1\t0\t1\t15\t5\n"
            "anchors\t1\t0\t1\t0\n"
            "local\t1\t0\t2\t10\t0\n"
            "pause\t1\t0\t2\t0\n"
            "dur\t1\t1\t3\t2\n", encoding="ascii")
        self.sounds = read_segments(self.plan, self.features)

    def test_feature_selection(self):
        sound = self.sounds[1]
        self.assertEqual(sound.context(self.layout, "transition"), ["lead=-2"])
        self.assertEqual(sound.context(self.layout.with_name("targets.layout"), "F2"), ["lead=15"])
        self.assertEqual(sound.context(self.layout, "consonant"), ["cls=1"])
        self.assertEqual(sound.start, 70)
        self.layout.write_text("uses dur absent int\n", encoding="ascii")
        with self.assertRaisesRegex(ValueError, "missing dur features"):
            sound.context(self.layout, "consonant")

    def test_syllable_head_and_pause(self):
        self.assertEqual([s.role for s in self.sounds.values()], ["nucleus", "consonant", "pause", "nucleus"])
        for i, track in ((0, "transition"), (0, "consonant"), (1, "nucleus"), (2, "transition")):
            with self.subTest(segment=i, track=track), self.assertRaises(ValueError):
                self.sounds[i].context(self.layout, track)

    def test_plain_text(self):
        for text in ("", " ", "a\0b", "\x60l1", "你好"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                trace(Path("unused"), "enus", text)

    def test_recording_and_session(self):
        def render(command, **options):
            session = command[command.index("--session") + 1]
            self.assertEqual(session.read_text(encoding="ascii"),
                             "lang kokr\ntext \\xc5\\xeb\\x5c\\x0a\\x61\nthen\n")
            for arg in command:
                if str(arg).startswith("L3="):
                    Path(arg[3:]).write_bytes(self.plan.read_bytes())
                if str(arg).startswith("features="):
                    Path(arg[9:]).write_bytes(self.features.read_bytes())
            command[command.index("-w") + 1].write_bytes(b"recording")

        path = self.plan.with_name("example.wav")
        with patch("spoken.subprocess.run", side_effect=render):
            segments = trace(Path("unused"), "kokr", "통\\\na", path)
            self.assertEqual(segments, self.sounds)
            self.assertEqual(path.read_bytes(), b"recording")
            path.write_bytes(b"keep")
            with self.assertRaises(FileExistsError):
                trace(Path("unused"), "kokr", "통\\\na", path)
            self.assertEqual(path.read_bytes(), b"keep")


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
