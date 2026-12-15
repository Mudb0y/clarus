"""Smoke-test the optional x64 ECI add-on with the NVDA stubs and its bundled DLL."""
import subprocess
import sys
import tempfile
import threading
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "stub"))

from logHandler import log
from speech.commands import IndexCommand, LangChangeCommand
from synthDriverHandler import synthDoneSpeaking, synthIndexReached


def check_driver():
    from clarusEci import SynthDriver

    assert SynthDriver.check()
    done = threading.Event()
    marks = []
    synthDoneSpeaking.register(lambda synth: done.set())
    synthIndexReached.register(lambda synth, index: marks.append(index))
    driver = SynthDriver()
    try:
        assert len(driver.availableVoices) == 15
        assert len(driver.availableVariants) == 8
        driver.variant = "2"
        driver.speak(["Hello.", IndexCommand(1), LangChangeCommand("fr_FR"), "Bonjour."])
        assert done.wait(20) and marks == [1] and driver._player.audio
        done.clear()
        driver.pause(True)
        driver.sampleRate = "22050"
        driver.speak(["Hello again.", IndexCommand(2)])
        assert not done.wait(0.1)
        driver.pause(False)
        assert done.wait(20) and marks == [1, 2] and driver._player.audio
        assert driver._player_rate == 22050
        assert not log.errors
    finally:
        driver.terminate()


if __name__ == "__main__":
    if sys.argv[1] == "--unpacked":
        sys.path.insert(0, str(Path(sys.argv[2]) / "synthDrivers"))
        check_driver()
    else:
        with tempfile.TemporaryDirectory() as work, zipfile.ZipFile(sys.argv[1]) as addon:
            assert {"LICENSE", "NOTICE", "notices/LICENCES"} <= set(addon.namelist())
            assert "name = clarusEci" in addon.read("manifest.ini").decode()
            addon.extractall(work)
            # Windows keeps the DLL locked until the Python process exits.
            subprocess.run([sys.executable, "-B", __file__, "--unpacked", work], check=True)
        print("Clarus ECI add-on passed")
