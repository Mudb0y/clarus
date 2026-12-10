#!/usr/bin/env python3
# Clarus for Linda: builds libeci and packs the add-on.
# MIT License; see LICENSE at the top of the Clarus repository.

"""Build the Clarus add-on for Linda.

	python3 addon/linda/build.py [--lib PATH] [--out DIR]

Without --lib, runs `make lib` at the top of the Clarus checkout and packs build/release/libeci.so.1.
The add-on is written to build/addon/clarus-<version>.nvda-addon unless --out names another directory.
"""

import argparse
import platform
import re
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLARUS = HERE.parent.parent


def machine() -> str:
	name = platform.machine().lower()
	return {"amd64": "x86_64", "arm64": "aarch64"}.get(name, name)


def version() -> str:
	match = re.search(r"^version\s*=\s*(\S+)", (HERE / "manifest.ini").read_text(), re.MULTILINE)
	if not match:
		sys.exit("manifest.ini has no version")
	return match.group(1)


def main() -> None:
	parser = argparse.ArgumentParser(
		description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
	)
	parser.add_argument("--lib", type=Path, help="a libeci.so.1 already built")
	parser.add_argument("--out", type=Path, default=CLARUS / "build" / "addon", help="where the add-on goes")
	args = parser.parse_args()
	lib = args.lib
	if lib is None:
		subprocess.run(["make", "-C", str(CLARUS), "lib"], check=True)
		lib = CLARUS / "build" / "release" / "libeci.so.1"
	if not lib.is_file():
		sys.exit(f"no library at {lib}")
	args.out.mkdir(parents=True, exist_ok=True)
	target = args.out / f"clarus-{version()}.nvda-addon"
	with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
		bundle.write(HERE / "manifest.ini", "manifest.ini")
		for path in sorted((HERE / "synthDrivers").rglob("*")):
			parts = path.relative_to(HERE).parts
			if path.is_file() and "__pycache__" not in parts and "lib" not in parts and path.suffix != ".pyc":
				bundle.write(path, path.relative_to(HERE).as_posix())
		bundle.write(lib, f"synthDrivers/clarus/lib/{machine()}/libeci.so.1")
	print(target)


if __name__ == "__main__":
	main()
