"""Run a packaged Linda driver with the NVDA stubs and its real ECI library.

Usage from the repository root: python3 tests/linda/driver.py path/to/clarus.nvda-addon
"""
import sys
import tempfile
import threading
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "nvda" / "stub"))

import addonHandler
import languageHandler
from speech.commands import IndexCommand, LangChangeCommand
from synthDriverHandler import synthDoneSpeaking, synthIndexReached

addonHandler.AddonError = RuntimeError
languageHandler.normalizeLanguage = lambda tag: tag.replace("-", "_")


def check_driver():
	from clarus import SynthDriver

	assert SynthDriver.check()
	done = threading.Event()
	marks = []
	synthDoneSpeaking.register(lambda synth: done.set())
	synthIndexReached.register(lambda synth, index: marks.append(index))
	driver = SynthDriver()
	try:
		engine = driver._engine
		instance = engine._h
		assert len(driver.availableVoices) == 15
		assert len(driver.availableVariants) == 8

		def speak(items):
			before = len(engine.player.audio)
			done.clear()
			driver.speak(items)
			assert done.wait(20), "speech did not finish"
			assert len(engine.player.audio) > before
			assert engine._h == instance

		driver.voice = "zhcn"
		speak(["你好。", IndexCommand(42), LangChangeCommand("zh_TW"), "你好。"])
		assert marks == [42]
		assert engine._language == 0x00060001
		driver.voice = "enus"
		speak(["Hello.", IndexCommand(43)])
		assert marks == [42, 43]
		for tag in ("fifi", "ptbr", "kokr", "zhtw", "zhcn"):
			driver.voice = tag
			driver.variant = "2"
			speak(["12345."])
	finally:
		driver.terminate()


if __name__ == "__main__":
	with tempfile.TemporaryDirectory() as work, zipfile.ZipFile(sys.argv[1]) as addon:
		assert {"LICENSE", "NOTICE", "notices/LICENCES"} <= set(addon.namelist())
		addon.extractall(work)
		sys.path.insert(0, str(Path(work) / "synthDrivers"))
		check_driver()
	print("Linda driver passed")
