"""Run with python3 -B tests/tools/test_rule_view.py from the checkout."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from types import SimpleNamespace
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/dev"))
from layout import Layout, compare_maps
from rule_view import (ACOUSTICS, acoustic_sources, coverage, duration_edit, entry_context, entry_line,
                       explain, formant_edit, length_names, named_edit,
                       level_edit, level_names, percent_edit, pitch_source, pitch_view, scope_lines, source_view, spoken_rows,
                       time_edit)
from phone_view import edit, local_action, query, read_phones, show_source
from spoken import read_pitch, read_segments, trace


class DiagnosticLayout(unittest.TestCase):
    def layout(self, rows):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "pitch.layout"
            path.write_text("vocab stress stress weak=0 strong=1\n"
                            "uses local stress cat stress\nuses local x int\n"
                            "set accented stress strong\nmap score local int\n"
                            + rows + "end\n", encoding="ascii")
            return Layout(path)

    def test_consumed_guards_and_unreachable_entries(self):
        layout = self.layout("  0 stress@accented x<0 x=1\n  1..2\n  3 stress=strong\n  4\n")
        # Entry 0 is contradictory. Entry 3 is shadowed even though its
        # predicate uses equality instead of set membership.
        self.assertEqual(list(layout.witnesses("score")), [
            (0, None), (1, {"stress": 1, "x": -2147483648}),
            (2, {"stress": 1}), (3, None), (4, {}),
        ])

    def test_entry_inputs(self):
        layout = self.layout("  0 stress=strong x<0 x=1\n  1..3\n")
        with patch("layout.Layout", return_value=layout):
            self.assertEqual(entry_context(None, "score", 2), ["stress=1"])
            for entry in (0, 4):
                with self.assertRaisesRegex(ValueError, "no reachable entry"):
                    entry_context(None, "score", entry)

    def test_entry_follows_source(self):
        inputs = [Path("targets.layout"), Path("test.rules")]
        with patch("rule_view.entry_context", return_value=["snd=6"]) as witness, \
                patch("rule_view.subprocess.run") as run, redirect_stdout(StringIO()):
            def select(track, selector, report, lines=()):
                run.return_value.stdout = f"model/targets {track}: 13  (entry 4 of 5)\n{report}\n"
                return entry_line(ROOT, inputs, track, lines, selector)

            for number in (10, 11):
                report = f"  level 1200Hz,1400Hz (test.rules:{number})\n  span end (test.rules:3)"
                self.assertEqual(select("F3", "entry:4.2", report), f"{number}.2")
                witness.assert_called_with(inputs[0], "F3", 4)
                self.assertIn("snd=6", run.call_args.args[0])
            self.assertEqual(select("AH", "entry:4", "  otherwise 2 (test.rules:8), record 3"), "8")
            self.assertEqual(select("nucleus", "entry:4", "  rule 1 (test.rules:9), duration 13ms"), "9")
            report = "  rule 2 (test.rules:5), contour (test.rules:3), decline (test.rules:1)"
            self.assertEqual(select("h-o0", "entry:4", report), "3")
            self.assertEqual(select("h-o0", "entry:4", "  rule 1 (test.rules:6), height 13%",
                                    ["#: kind heights percent"]), "6")
            with self.assertRaisesRegex(ValueError, "cannot identify"):
                select("F3", "entry:4", "  span end (test.rules:3)")
            with self.assertRaisesRegex(ValueError, "expected entry 3"):
                select("AH", "entry:3", "")
            for bad in ("entry:-1", "entry:4.1", "entry:4x"):
                with self.assertRaisesRegex(ValueError, "entry:NUMBER"):
                    select("AH", bad, "")
            run.reset_mock()
            for existing in ("13", "short-a", "7.1"):
                self.assertEqual(select("F2", existing, ""), existing)
            run.assert_not_called()

    def test_singleton_equivalence(self):
        old = self.layout("  0 stress@accented x<0 x=1\n  1..3\n")
        compare_maps(old, self.layout("  0 stress=strong x<0 x=1\n  1\n  2..3\n"))
        for change in ("stress=weak x<0 x=1", "stress=strong x<0 x=2", "stress=1 x=1 x<0"):
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, "changed score entry 0"):
                compare_maps(old, self.layout(f"  0 {change}\n  1..3\n"))

    def test_signed_limits_and_numbering(self):
        layout = self.layout("  0 x<-2147483648\n  1 x=2147483647\n  2\n")
        self.assertEqual(list(layout.witnesses("score")),
                         [(0, None), (1, {"x": 2147483647}), (2, {})])
        for rows in ("  0 x<2\n", "  0..2 x<2\n", "  1\n", "  0\n  1\n"):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                list(self.layout(rows).witnesses("score"))


class PitchViewer(unittest.TestCase):
    def test_pitch_columns_and_source(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "points.tsv"
            path.write_text(
                "utt\tstretch\tpoint\ttime_ms\tparam\tvalue\tseg\tseg_at\tkind\tclarus_rule\n"
                "1\t0\t0\t36\tF0\t1025\t0\t0\tpoint\t262162\n"
                "1\t0\t2\t0\tAV\t48\t0\t0\tpoint\t16782554\n"
                "1\t0\t103\t216\tF0\t863\t2\t3\tpoint\t1048830\n", encoding="ascii")
            points = read_pitch(path)
            with path.open("a", encoding="ascii") as output:
                output.write("1\t1\t123\t36\tF0\t1025\t5\t5\tpoint\t262162\n")
            more = read_pitch(path)
        self.assertEqual(list(points), [0, 103])
        output = StringIO()
        data = ROOT / "lang/zhcn/data"
        with redirect_stdout(output):
            self.assertEqual(pitch_view(data, points, 103), ("nuclear-final.1", 254))
        self.assertEqual(output.getvalue().splitlines()[1].split(),
                         ["103", "216", "86.3", "2", "nuclear-final.1", "heights-final.rules", "254"])
        with self.assertRaisesRegex(ValueError, "no pitch point"):
            pitch_view(data, points, 2)
        output = StringIO()
        with redirect_stdout(output):
            self.assertEqual(pitch_view(data, more, 123), ("first.1", 18))
        self.assertIn("# Stretch 1", output.getvalue())
        self.assertNotIn("# Stretch 0", output.getvalue())

    def test_rank_fallback_and_constants(self):
        # A rank is eligible only when it has both a height and a time.
        outputs = {"h-o2", "h-o1", "t-o1"}
        self.assertEqual(pitch_source((2 << 16) | 7, outputs, set()), ("ordinary.3", "ordinary.2", 7))
        outputs.add("t-o2")
        self.assertEqual(pitch_source(2 << 16, outputs, {"ordinary.3"}), ("ordinary.3", "pitch.rules", None))
        with self.assertRaisesRegex(ValueError, "no height and placement"):
            pitch_source(7, outputs, set())

    def test_pitch_percentages(self):
        lines = ["when stress=none -> -10%", "  otherwise -> 70% -15pp if next-height<-25%"]
        percent_edit(lines, "2=+5pp")
        percent_edit(lines, "2=-5%")
        percent_edit(lines, "1=6%")
        self.assertEqual(lines, ["when stress=none -> 6%", "  otherwise -> -5% +5pp if next-height<-25%"])
        for bad in ("0=5%", "3=1%", "1=+5pp", "2=0pp", "2=+0pp", "2=32765%", "2=6", "1=-32768%"):
            with self.assertRaises(ValueError):
                percent_edit(lines, bad)

    def test_recorded_height_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            plan = Path(tmp) / "points.tsv"
            heights = Path(tmp) / "heights.tsv"
            layout = Path(tmp) / "pitch.layout"
            layout.write_text("uses pitch h_next int\nuses pitch item_count int\n", encoding="ascii")
            plan.write_text(
                "stretch\tpoint\ttime_ms\tparam\tvalue\tseg\tclarus_rule\n"
                "1\t12\t20\tF0\t910\t7\t4\n"
                "1\t13\t55\tF0\t1050\t7\t131070\n", encoding="ascii")
            # Backward height prediction precedes the second target's accent override.
            rows = ("utt\tstretch\tseg\trank\theight\tsource\titem_count\th_next\ttone\n"
                    "1\t1\t7\t1\t60\tranked\t2\t-1\t3\n"
                    "1\t1\t7\t0\t40\tranked\t2\t60\t3\n")
            heights.write_text(rows, encoding="ascii")
            with self.assertRaisesRegex(ValueError, "inconsistent height"):
                read_pitch(plan, heights)
            override = "1\t1\t7\t1\t70\tlaw-i0" + "\t0" * 40 + "\n"
            heights.write_text(rows + override, encoding="ascii")
            points = read_pitch(plan, heights)
            self.assertEqual(points[12].height.value, 40)
            self.assertEqual(points[12].height.context(layout), ["h_next=60", "item_count=2"])
            self.assertEqual(points[13].height.source, "law-i0")
            self.assertEqual(points[13].height.context(layout), ["trace=" + ",".join(["0"] * 40)])
            heights.write_text(rows + override * 2, encoding="ascii")
            with self.assertRaisesRegex(ValueError, "duplicate height"):
                read_pitch(plan, heights)

    def test_check_rendered_height(self):
        inputs = [Path("pitch.layout"), Path("accents.rules")]
        lines = ["height opening", "  if clash=yes", "    otherwise -> 70%", "  end"]
        with patch("rule_view.subprocess.run") as run:
            run.return_value.stdout = "model/pitch law-i0: 70% (entry 0 of 1, rule 1, accents.rules:3)\n"
            with self.assertRaisesRegex(ValueError, "recorded height 60%"):
                explain(ROOT, inputs, "law-i0", [], lines, None, 60)
            with redirect_stdout(StringIO()) as output:
                explain(ROOT, inputs, "law-i0", [], lines, None, 70)
            text = output.getvalue()
            self.assertEqual(text.count("model/pitch law-i0"), 1)
            self.assertIn("height opening", text)
            self.assertIn("if clash=yes", text)
            self.assertIn(">      3", text)

    def test_special_entries(self):
        for code, label in ((65534, "accents.rules"), (65535, "forced")):
            self.assertEqual(pitch_source((4 << 16) | code, set(), set()), ("first.1", label, None))
        with self.assertRaisesRegex(ValueError, "unknown pitch class"):
            pitch_source(28 << 16, set(), set())


class PhoneViewer(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        (self.base / "phones.tsv").write_text(
            "phoneme\th\ttypable\nphoneme\tC\ttypable\nsound\t_\tpause\nsound\tt\t-\nsound\tS\t-\n")
        self.plan = self.base / "plan"
        self.plan.write_text(
            "utt\tstretch\tseg\tsound\tof\tonset\tsyll\tstart_ms\n"
            "1\t0\t0\t_\t-\t-\t-\t0\n1\t0\t1\tt\tC\th\t0\t25\n1\t0\t2\tS\tinserted\t-\t0\t35\n")
        self.features = self.base / "phones"
        self.features.write_text(
            "utt\tstretch\tphone\tfirst_seg\tkind\tdecision\trecord\tph\tph_prev\tph_next\tju_before\tstress\tcls_next\n"
            "1\t0\t0\t1\tclause\t1\t0\t0\t65535\t1\t5\t0\t7\n"
            "1\t0\t1\t1\tclause\t2\t2,1,1,1,2,-2,4\t1\t0\t65535\t0\t1\t65535\n")

    def read(self):
        return read_phones(self.plan, self.features, self.base)

    def test_silent_and_split(self):
        silent, split = self.read().values()
        self.assertFalse(silent.segments)
        self.assertIsNone(silent.start)
        self.assertEqual(list(split.segments), [1, 2])
        self.assertEqual(split.start, 25)
        self.assertEqual(split.output, "t=C/aspirate S=inserted/linked")
        self.assertEqual(split.inputs, ("phone=C", "previous=h", "next=edge", "boundary=none",
                                        "stress=primary", "next-class=edge"))

    def test_mismatch(self):
        phone = self.read()[1]
        answer = "spelling realise.rules:3\naction realise.rules:4\nclause 2  plain\nrecord 2 1 1 1 2 -2 4\n"
        for wrong in (answer.replace("clause 2", "clause 1"), answer.replace("-2 4", "-2 0")):
            with patch("phone_view.subprocess.check_output", return_value=wrong):
                with self.assertRaisesRegex(ValueError, "disagrees with the source"):
                    query(ROOT, self.base, self.base / "realise.rules", phone, verify=True)
        self.plan.write_text(self.plan.read_text().replace("inserted", "-"))
        with self.assertRaisesRegex(ValueError, "segment 2"):
            self.read()

    def test_pattern_and_site(self):
        lines = ["copy C", "contexts", "pattern onset", "  within previous h",
                 "    when two-back h -> double-h", "    otherwise aspirate", "  end", "end",
                 "on C", "  within after word", "    apply onset", "  end", "  apply onset", "  otherwise plain", "end"]
        locations = {1: "spelling", 11: "apply", 10: "within", 4: "within", 6: "action"}
        with redirect_stdout(StringIO()) as output:
            show_source("realise.rules", lines, locations)
        self.assertIn("pattern onset", output.getvalue())
        self.assertIn("on C", output.getvalue())
        self.assertEqual(output.getvalue().count("apply onset"), 1)
        change = edit(lines, locations, self.read()[1], "plain", None)
        self.assertEqual(local_action(lines, locations, *change), (11, [
            "    within previous h", "      when two-back h -> double-h", "      otherwise plain", "    end"]))
        with self.assertRaisesRegex(ValueError, "use --try-action"):
            local_action(lines, {14: "action"}, 14, ["  otherwise mute"])

    def test_group_and_edit(self):
        phone = self.read()[1]
        lines = ["prefix _ h C", "group first h", "group both $first C",
                 "when phone $both -> plain", "otherwise plain"]
        locations = {1: "spelling", 4: "action"}
        with redirect_stdout(StringIO()) as output:
            show_source("realise.rules", lines, locations)
        self.assertIn("group first h", output.getvalue())
        self.assertEqual(edit(lines, locations, phone, None, "t S"), (1, ["prefix _ h", "spell C t S"]))
        self.assertEqual(edit(lines, locations, phone, "mute", None), (4, ["when phone $both -> mute"]))
        self.assertEqual(edit(["trace C t S"], {1: "spelling"}, phone, None, "S"), (1, ["trace C S"]))
        for bad in ("", "plain # a", "plain\nend", "mute\0"):
            with self.assertRaises(ValueError):
                edit(lines, locations, phone, bad, None)
        with self.assertRaisesRegex(ValueError, "default spelling"):
            edit(lines, {1: "spelling"}, phone, "plain", None)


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

    def test_stretch_times(self):
        output = StringIO()
        with redirect_stdout(output):
            starts = [sound.start for sound in spoken_rows(self.sounds, None)]
        self.assertEqual(starts, [0, 70, 120, 0])
        self.assertEqual(output.getvalue().count("# Stretch"), 2)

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
    def test_edit_time(self):
        pulse = "  when before=n -> pulse high low A A+15 +1ms M +0ms R-10 +1ms R  # keep R"
        self.assertEqual(time_edit(pulse, "2=A>R@1/3"), pulse.replace("A+15", "A>R@1/3"))
        self.assertEqual(time_edit(pulse, "7=+3ms"), pulse.replace("R-10 +1ms", "R-10 +3ms"))
        ordinary = "otherwise -> fall-base-2dB attack(duration,2ms) down vowel-drop +1ms R"
        self.assertEqual(time_edit(ordinary, "2=M-3"), ordinary.replace("+1ms", "M-3"))
        for change in ("1=+0ms", "0=A", "9=R", "4=S", "1=", "1=A +1ms", "2=+1", "3=20dB"):
            with self.subTest(change=change), self.assertRaises(ValueError):
                time_edit(ordinary, change)
        with self.assertRaisesRegex(ValueError, "0 points"):
            time_edit("otherwise -> omit", "1=A")

    def test_preview_linked_times(self):
        inputs = [Path("targets.layout"), Path("aspiration.rules")]
        lines = ["excitation AH", "otherwise -> 25dB A A+15 45dB +1ms R"]
        reply = ("model/targets AH: record 1 25 25 45 45  (entry 3 of 10)\n"
                 "  rule 1 (aspiration.rules:2), record 1\n"
                 "  AH point 1, 25 at A\n  AH point 2, 25 at A+15\n"
                 "  AH point 3, 45 at A+16\n  AH point 4, 45 at R\n")
        changed = reply.replace("A+15", "A+10").replace("A+16", "A+11")
        with patch("rule_view.definitions", return_value={}), patch("rule_view.subprocess.run") as run:
            run.side_effect = [SimpleNamespace(stdout=s) for s in (reply, changed)]
            with redirect_stdout(StringIO()) as output:
                explain(ROOT, inputs, "AH", [], lines, 3, try_time="2=A+10")
            text = output.getvalue()
            self.assertIn("AH point 2, 25 dB  A+15 -> A+10", text)
            self.assertIn("AH point 3, 45 dB  A+16 -> A+11", text)
            self.assertIn("25dB A A+15 45dB +1ms R", lines[1])
            self.assertFalse(run.call_args.args[0][-1].exists())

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

    def test_duration_scope_and_edits(self):
        lines = [
            "nucleus",
            "length short-_a 31.2ms",
            "when stress=none -> short-_a-1ms +2ms if before=stops,n",
            "when stress=primary -> by-head(short-_a,40ms)",
            "otherwise -> 99ms  +6ms if word-size=under-6 # adjust",
        ]
        self.assertEqual(list(length_names(lines[2])), ["short-_a"])
        self.assertEqual(scope_lines(lines, "nucleus", "short-_a"), {3, 4})
        self.assertEqual(scope_lines(lines, "nucleus", "5"), {5})
        duration_edit(lines, "5=95ms", 1)
        duration_edit(lines, "5=-3ms", 1)
        self.assertEqual(lines[4], "otherwise -> 95ms  -3ms if word-size=under-6 # adjust")
        duration_edit(lines, "3=+0.1ms", 10)
        self.assertEqual(lines[2], "when stress=none -> short-_a-1ms +0.1ms if before=stops,n")
        for change in ("0=3ms", "2=3ms", "3=3ms", "4=+5ms", "5=1.1ms", "5=+2.01ms", "6=0ms"):
            with self.subTest(change=change), self.assertRaises(ValueError):
                duration_edit(lines, change, 1)

    def test_shared_duration_adjustments(self):
        lines = [
            "nucleus",
            "length long-e 98ms",
            "adjustment trim *5/6 if after=nasals # local",
            "when sound=e -> long-e-1ms with trim",
            "when sound=i -> 117ms *5/6 if stress=none",
            "otherwise -> 93ms with trim",
        ]
        self.assertEqual(list(length_names(lines[3])), ["long-e", "trim"])
        self.assertEqual(scope_lines(lines, "nucleus", "trim"), {4, 6})
        with patch("rule_view.definitions", return_value={"nasals": (1, "group nasals m n")}), \
                redirect_stdout(StringIO()) as output:
            source_view(lines, {4}, ROOT, "nucleus")
        for part in ("group nasals", "length long-e", "adjustment trim"):
            self.assertIn(part, output.getvalue())
        duration_edit(lines, "5=*3/4", 1)
        duration_edit(lines, "6=100ms", 1)
        self.assertEqual(lines[4], "when sound=i -> 117ms *3/4 if stress=none")
        self.assertEqual(lines[5], "otherwise -> 100ms with trim")
        with self.assertRaisesRegex(ValueError, "shared adjustment"):
            duration_edit(lines, "6=-1ms", 1)
        for value in ("*4/5", "-1ms"):
            named_edit(ROOT, lines, f"trim={value}", False, True, 1)
            self.assertEqual(lines[2], f"adjustment trim {value} if after=nasals # local")
        for value in ("1ms", "*-5/6", "*0/2", "*3/0", "*2147483648/1", "+0.1ms"):
            with self.assertRaises(ValueError):
                named_edit(ROOT, lines, f"trim={value}", False, True, 1)

    def test_level_scope(self):
        lines = [
            "excitation AV",
            "level fall 3dB",
            "level short fall-1dB",
            "level linked short",
            "when sound=a -> 50dB attack(transition,2ms) down linked R",
            "otherwise -> 50dB A down fall+1dB R",
            "excitation AH",
            "level fall 1dB",
            "otherwise -> fall A",
        ]
        self.assertEqual(scope_lines(lines, "AV", "fall"), {5, 6})
        self.assertEqual(scope_lines(lines, "AV", "short"), {5})
        self.assertEqual(scope_lines(lines, "AV", "6"), {6})
        self.assertEqual(scope_lines(lines, "AH", "fall"), {9})
        with self.assertRaisesRegex(ValueError, "not an answer"):
            scope_lines(lines, "AV", "9")
        with self.assertRaisesRegex(ValueError, "unknown level"):
            scope_lines(lines, "AH", "short")
        with self.assertRaisesRegex(ValueError, "omits"):
            scope_lines(["glottal OQ DI", "level modal 3 -"], "DI", "modal")

    def test_projected_cells(self):
        labels = ["pause", "i", "u", "n"]
        rows = [b"5 21 1 1", b"5 21 1 2", b"5 22 2 2", b"6 22 3 2147483647", b"6 23 -2147483648 0"]
        self.assertEqual(coverage(rows, {5}, labels), ({21, 22}, {22}, ["i", "u"]))
        self.assertEqual(coverage(rows, {5, 6}, labels),
                         ({21, 22, 23}, set(), labels + ["(other integer values)"]))

    def test_formant_literals(self):
        lines = [
            "frequency high 2400Hz",
            "level F3",
            "  alternate glide(2500Hz,2400Hz,17ms) when formants=reduced",
            "  alternate last high,2400Hz unless rate=8k",
            "  when formants=reduced -> alt(2400Hz)@end",
            "  otherwise -> 2400Hz,alt(2400Hz)@release",
            "  when sound=a -> glide(alt(high),2400Hz,17ms)@release",
            "  alternate 3600Hz when formants=reduced",
            "  otherwise -> raw(-103)",
            "  otherwise -> omit",
            "  alternate first when rate=8k",
            "span F3",
            "otherwise -> release",
        ]
        for change, expected in {
            "3.1=2550Hz": "  alternate glide(2550Hz,2400Hz,17ms) when formants=reduced",
            "3.2=2220Hz": "  alternate glide(2500Hz,2220Hz,17ms) when formants=reduced",
            "4.2=2200Hz": "  alternate last high,2200Hz unless rate=8k",
            "5=2300Hz": "  when formants=reduced -> alt(2300Hz)@end",
            "6.2=2250Hz": "  otherwise -> 2400Hz,alt(2250Hz)@release",
            "7.2=2200Hz": "  when sound=a -> glide(alt(high),2200Hz,17ms)@release",
            "8=3651Hz": "  alternate 3651Hz when formants=reduced",
        }.items():
            with self.subTest(change=change):
                edited = lines.copy()
                index = int(change.split("=")[0].split(".")[0]) - 1
                formant_edit(edited, "F3", change)
                self.assertEqual(edited, lines[:index] + [expected] + lines[index + 1:])
        for where in ("0", "1", "2", "3", "3.0", "3.3", "5.1", "5.2", "9", "10", "12", "13", "14"):
            with self.subTest(where=where), self.assertRaises(ValueError):
                formant_edit(lines, "F3", f"{where}=3000Hz")
        for value in ("-1Hz", "32768Hz", "3000", "3000Hz@release", "a"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                formant_edit(lines, "F3", f"8={value}")
        for where, name in (("4.1", "high"), ("7.1", "high"), ("11", "first")):
            with self.assertRaisesRegex(ValueError, f"try {name}="):
                formant_edit(lines, "F3", f"{where}=3000Hz")
        with self.assertRaises(ValueError):
            formant_edit(lines, "F2", "8=3651Hz")

    def test_formant_references(self):
        lines = [
            "frequency low 2201Hz",
            "frequency high 2400Hz",
            "frequency mid mean(low,high)",
            "frequency unused 2600Hz",
            "level F3",
            "when sound=a -> alt(low),alt(mid)",
            "alternate last glide(high,mid,17ms) when formants=reduced",
        ]
        self.assertEqual(scope_lines(lines, "F3", "low"), {6, 7})
        self.assertEqual(scope_lines(lines, "F3", "high"), {6, 7})
        self.assertEqual(scope_lines(lines, "F3", "unused"), set())
        self.assertEqual(scope_lines(lines, "F3", "7"), {7})
        for number in (6, 7):
            with self.subTest(line=number):
                output = StringIO()
                with redirect_stdout(output):
                    source_view(lines, {number}, ROOT / "lang/fifi/data", "F3")
                for i in (0, 1, 2, 4, number - 1):
                    self.assertIn(lines[i], output.getvalue())
                self.assertNotIn(lines[3], output.getvalue())

    def test_formant_scope_excludes_placements_and_other_columns(self):
        lines = [
            "frequency last 1100Hz",
            "frequency release 1250Hz",
            "frequency ms 1500Hz",
            "frequency glide 1300Hz",
            "span F2 F3",
            "otherwise -> release",
            "level F2 F3",
            "otherwise -> last@release release",
            "level F4",
            "when sound=a -> glide(1100Hz,release,16ms) # last",
            "alternate last unless rate=8k",
        ]
        self.assertEqual(scope_lines(lines, "F2", "last"), {8})
        self.assertEqual(scope_lines(lines, "F2", "release"), set())
        self.assertEqual(scope_lines(lines, "F3", "release"), {8})
        self.assertEqual(scope_lines(lines, "F4", "release"), {10})
        self.assertEqual(scope_lines(lines, "F4", "last"), {11})
        for key in ("ms", "glide"):
            self.assertEqual(scope_lines(lines, "F4", key), set())
        for key in ("1", "6", "11"):
            with self.assertRaises(ValueError):
                scope_lines(lines, "F2", key)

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
