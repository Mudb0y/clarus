"""Check which costs the speech benchmark measures."""

import ctypes as c
import os
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
import bench_speech
from compare_cases import Language


class Bench(unittest.TestCase):
    def setUp(self):
        self.lib = Mock()
        self.tags = {}

        def create(tag, output):
            slot = len(self.tags) + 1
            c.cast(output, c.POINTER(c.c_void_p))[0] = slot
            self.tags[slot] = tag
            return 0

        self.lib.clarus_engine_new.side_effect = create
        self.lib.clarus_engine_language.side_effect = lambda ptr: c.pointer(Language(self.tags[ptr.value]))
        self.lib.clarus_engine_speak.return_value = 0

    def measure(self):
        with patch.object(bench_speech, "load_library", return_value=self.lib), \
             patch.object(bench_speech, "anonymous_kib", side_effect=[100, 120, 132]), \
             patch.object(bench_speech, "process_time_ns", side_effect=[
                 0, 3_000_000, 4_000_000, 9_000_000, 9_000_000, 17_000_000]):
            return bench_speech.measure("build", ["en-GB", "ja-JP"], 2, after="en-US")

    def test_passes_exclude_prior_locale_and_warmup(self):
        self.assertEqual(self.measure(), (3, 4, 20, 32))
        self.assertEqual(list(self.tags.values()), [b"en-US", b"en-GB", b"ja-JP"])
        spoken = [call.args[0].value for call in self.lib.clarus_engine_speak.call_args_list]
        self.assertEqual(spoken, [2, 3] * 3)
        self.assertEqual(self.lib.clarus_engine_free.call_count, 3)

    def test_listing_cost_and_first_pass_count_once(self):
        self.lib.clarus_language_count.return_value = 2
        self.lib.clarus_language_get.side_effect = [
            c.pointer(Language(b"en-GB", voice_count=2)), c.pointer(Language(b"ja-JP", voice_count=1))]
        self.lib.clarus_language_voice.return_value = 1
        with patch.object(bench_speech, "load_library", return_value=self.lib), \
             patch.object(bench_speech, "anonymous_kib", side_effect=[100, 105, 120, 132]), \
             patch.object(bench_speech, "process_time_ns", side_effect=[
                 ms * 1_000_000 for ms in (0, 2, 4, 7, 9, 14, 15, 23)]):
            row = bench_speech.measure("build", ["ja-JP"], 2, list_voices=True)
        self.assertEqual(row, (3, 4, 20, 32, 5, 10, 3, 2, 5))
        self.assertEqual(self.lib.clarus_language_voice.call_count, 3)
        self.assertEqual(list(self.tags.values()), [b"ja-JP"])
        self.assertEqual(self.lib.clarus_engine_speak.call_count, 3)

    def test_incomplete_listing_fails_before_open(self):
        self.lib.clarus_language_count.return_value = 1
        self.lib.clarus_language_get.return_value = c.pointer(Language(b"ja-JP", voice_count=1))
        self.lib.clarus_language_voice.return_value = None
        with self.assertRaisesRegex(RuntimeError, "missing voice 0 for ja-JP"):
            bench_speech.visit_voices(self.lib, ["ja-JP"])
        self.lib.clarus_language_voice.return_value = 1
        with self.assertRaisesRegex(RuntimeError, "missing language en-GB"):
            bench_speech.visit_voices(self.lib, ["en-GB"])

    def test_later_open_failed(self):
        create = self.lib.clarus_engine_new.side_effect
        self.lib.clarus_engine_new.side_effect = lambda tag, out: 1 if tag == b"ja-JP" else create(tag, out)
        with self.assertRaisesRegex(RuntimeError, "cannot open ja-JP"):
            self.measure()
        self.lib.clarus_engine_speak.assert_not_called()
        self.assertEqual(self.lib.clarus_engine_free.call_count, 2)

    def test_fallback_is_not_a_measurement(self):
        self.lib.clarus_engine_language.side_effect = lambda ptr: c.pointer(Language(b"en-US"))
        with self.assertRaisesRegex(RuntimeError, "does not provide en-GB"):
            self.measure()
        self.lib.clarus_engine_speak.assert_not_called()
        self.assertEqual(self.lib.clarus_engine_free.call_count, 3)


@unittest.skipUnless(os.environ.get("CLARUS_PREFIX") and sys.platform == "linux",
                     "set CLARUS_PREFIX to a native Linux install")
class Native(unittest.TestCase):
    def test_group_order_and_columns(self):
        command = [sys.executable, "-B", bench_speech.__file__, os.environ["CLARUS_PREFIX"],
                   "--language", "es-MX", "--language", "es-ES", "--rounds", "1", "--repeats", "1"]
        rows = subprocess.check_output(command, text=True).splitlines()
        self.assertIn("utterance_ms", rows[0])
        self.assertEqual([row.split("\t")[0] for row in rows[1:]], ["es-MX", "es-ES"])
        header, row = subprocess.check_output(command + ["--together"], text=True).splitlines()
        self.assertIn("pass_ms", header)
        self.assertEqual(row.split("\t")[0], "es-MX,es-ES")
        for flag in ("--startup", "--list-voices"):
            header, row = subprocess.check_output(command + ["--together", flag], text=True).splitlines()
            values = dict(zip(header.split("\t"), row.split("\t"), strict=True))
            if flag == "--list-voices":
                self.assertGreaterEqual(float(values["voices"]), 16)
            else:
                self.assertNotIn("list_ms", values)
            total = sum(float(values.get(key, 0)) for key in ("first_ms", "init_ms", "list_ms"))
            self.assertAlmostEqual(float(values["startup_ms"]), total, delta=0.003)


if __name__ == "__main__":
    unittest.main()
