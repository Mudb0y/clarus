"""Public event comparison and the language case input format."""

import ctypes as c
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
from compare_cases import (AUDIO, END, MARK, PHONEME, SOUND, Case, Event, cases,
                           compare, library, polish_charset, read_cases, render, snapshot)
from compare_speech import SAMPLES


class Inputs(unittest.TestCase):
    def read(self, text, code="enus"):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "cases.tsv"
            path.write_bytes(text)
            return list(read_cases(path, code, polish_charset()))

    def test_scoped_settings(self):
        rows = self.read(b"# ignore\n\n!set annotations=1\n!set number-mode=0\n1984\twords\tself\n"
                         b"!set annotations=0\n!set number-mode=1\n1984\twords\tself\n")
        self.assertEqual(rows, [Case("enus/cases.tsv:5", b"1984", ((17, 0),), 1),
                                Case("enus/cases.tsv:8", b"1984", ((17, 1),), 0)])
        self.assertEqual(self.read(b"1984\twords\tself\n")[0].settings, ())

    def test_native_bytes(self):
        for code, raw, expected in [
            ("plpl", br"\x8Baba", "żaba"),
            ("eses", b"caf\xe9", "café"),
            ("jajp", br"\x83\x79\x83\x7C", "ペポ"),
            ("kokr", br"\xBA\xCE", "부"),
            ("zhcn", br"\xCB\xC9", "松"),
            ("zhtw", br"\xAAQ", "松"),
        ]:
            with self.subTest(code=code):
                row, = self.read(raw + b"\treading\tself\n", code)
                self.assertEqual(row.text, expected.encode())

    def test_bad_rows_report_location(self):
        for row in [b"missing field\tself", b"!set unknown=0", b"!set builtin-dict=-1",
                    b"!set annotations=2", br"\x83" + b"\tbad\tself"]:
            with self.subTest(row=row), self.assertRaisesRegex(ValueError, "jajp/cases.tsv:1"):
                self.read(row, "jajp")

    def test_each_language_has_inputs(self):
        for tag in SAMPLES:
            with self.subTest(tag=tag):
                self.assertGreater(len(list(cases(tag))), 0)


class Events(unittest.TestCase):
    def test_copy_before_callback_returns(self):
        block = (c.c_int16 * 2)(32, -1024)
        event = Event(AUDIO, 11025, 2**40, c.addressof(block), 2)
        captured = snapshot(event)
        expected = bytes(block)
        block[0] = 0
        self.assertEqual(captured, (AUDIO, 11025, 2**40, expected))

    def test_metadata(self):
        event = Event(MARK, 8000, 7, id=35)
        self.assertEqual(snapshot(event), (MARK, 8000, 7, (35, None)))
        event.name = b"middle"
        self.assertEqual(snapshot(event)[3], (35, b"middle"))
        event.type = SOUND
        self.assertEqual(snapshot(event)[3], b"middle")
        event.type = PHONEME
        event.name = b"S"
        event.mouth[2] = 133
        recorded = snapshot(event)
        event.mouth[2] = 42
        self.assertEqual(recorded[3], (b"S", bytes([0, 0, 133, 0, 0, 0, 0, 0])))
        self.assertNotEqual(recorded, snapshot(event))

    def test_incomplete_or_changed_output(self):
        case = Case("enus/test.tsv:7", b"Hello", (), 0)
        audio = (AUDIO, 8000, 0, b"\0\0")
        end = (END, 8000, 1, None)
        self.assertEqual(compare(case, [audio, end], [audio, end]), 2)
        for actual, index in [([audio], 2), ([audio, end, end], 3), ([audio, (END, 8000, 2, None)], 2)]:
            with self.assertRaisesRegex(ValueError, f"test.tsv:7 event {index}"):
                compare(case, [audio, end], actual)
        with self.assertRaisesRegex(ValueError, "test.tsv:7 event 1"):
            compare(case, [audio, end], [(AUDIO, 8000, 0, b"\0\1"), end])

    def test_invalid_callback_payload(self):
        with self.assertRaises(ValueError):
            snapshot(Event(AUDIO, 8000, 0, None, 2))
        with self.assertRaises(ValueError):
            snapshot(Event(99, 8000, 0))


@unittest.skipUnless(os.environ.get("CLARUS_PREFIX"), "set CLARUS_PREFIX to a native install")
class Native(unittest.TestCase):
    def test_reject_same_library(self):
        prefix = Path(os.environ["CLARUS_PREFIX"])
        script = Path(__file__).resolve().parents[2] / "tools/dev/compare_cases.py"
        result = subprocess.run([sys.executable, "-B", script, prefix, prefix / "lib/libclarus.so"],
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn("select two different libraries", result.stderr)

    def test_whole_and_marked(self):
        lib = library(Path(os.environ["CLARUS_PREFIX"]))
        row = Case("frfr/test.tsv:1", "café au lait".encode(), (), 0)
        for mode in ["normal", "varied", "marked"]:
            events = render(lib, "fr-FR", row, 9, mode)
            self.assertEqual(events[-1][0], END)
            self.assertTrue(any(event[0] == PHONEME for event in events))
            self.assertTrue(any(event[0] == AUDIO for event in events))
            self.assertEqual({event[1] for event in events}, {11025 if mode == "normal" else 48000})
            markers = [event[3][0] for event in events if event[0] == MARK]
            self.assertEqual(markers, [10] if mode == "marked" else [])


if __name__ == "__main__":
    unittest.main()
