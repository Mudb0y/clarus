"""Capture native generator output and assemble the NVDA add-on."""
import subprocess
import sys
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent


def package(output, addon_manifest, dll, datac, packs):
    notices = {"LICENCES"}
    for pack in packs:
        manifest = subprocess.check_output([datac, "--dump", pack], text=True, encoding="utf-8", errors="replace")
        notices.update(line.removeprefix("notice ") + ".txt"
                       for line in manifest.splitlines() if line.startswith("notice "))
    temporary = output.with_suffix(".tmp")
    try:
        with ZipFile(temporary, "w", ZIP_DEFLATED) as archive:
            archive.write(addon_manifest, "manifest.ini")
            archive.write(HERE / "clarus.py", "synthDrivers/clarusEci.py")
            archive.write(dll, "synthDrivers/clarusEciNative/eci.dll")
            for name in ("LICENSE", "NOTICE"):
                archive.write(ROOT / name, name)
            for name in sorted(notices):
                archive.write(ROOT / "notices" / name, f"notices/{name}")
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    action, output, *args = sys.argv[1:]
    output = Path(output)
    if action == "capture":
        output.write_bytes(subprocess.check_output(args))
    elif action == "package":
        package(output, args[0], args[1], args[2], args[3:])
    else:
        raise SystemExit(f"Unknown action: {action}")
