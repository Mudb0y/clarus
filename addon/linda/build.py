#!/usr/bin/env python3
# Clarus for Linda: builds libeci and packs the add-on.
# MIT License; see LICENSE at the top of the Clarus repository.

"""Build the Clarus add-on for Linda.

	python3 addon/linda/build.py [--lib PATH] [--out DIR]

Without --lib, builds zig-out/lib/libeci.so.1 using Zig with ECI enabled.
The add-on is written to zig-out/linda/clarus-<version>.nvda-addon unless --out names another directory.
"""

import argparse
import struct
import re
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLARUS = HERE.parent.parent


def machine(lib: Path) -> str:
	"""Use the ELF header so a cross-built library gets the correct directory."""
	with lib.open("rb") as f:
		header = f.read(20)
	if len(header) != 20 or header[:6] != b"\x7fELF\x02\x01":
		sys.exit(f"expected a 64-bit little-endian ELF library at {lib}")
	kind, arch = struct.unpack_from("<HH", header, 16)
	if kind != 3 or arch not in (62, 183):
		sys.exit(f"expected an x86_64 or aarch64 shared library at {lib}")
	return {62: "x86_64", 183: "aarch64"}[arch]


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
	parser.add_argument("--out", type=Path, default=CLARUS / "zig-out" / "linda", help="where the add-on goes")
	args = parser.parse_args()
	lib = args.lib
	if lib is None:
		subprocess.run(["zig", "build", "-Deci", "-Doptimize=ReleaseSmall"], cwd=CLARUS, check=True)
		lib = CLARUS / "zig-out" / "lib" / "libeci.so.1"
	if not lib.is_file():
		sys.exit(f"no library at {lib}")
	arch = machine(lib)
	args.out.mkdir(parents=True, exist_ok=True)
	target = args.out / f"clarus-{version()}.nvda-addon"
	with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
		bundle.write(HERE / "manifest.ini", "manifest.ini")
		for name in ("LICENSE", "NOTICE"):
			bundle.write(CLARUS / name, name)
		for path in sorted((CLARUS / "notices").rglob("*")):
			if path.is_file():
				bundle.write(path, path.relative_to(CLARUS).as_posix())
		for path in sorted((HERE / "synthDrivers").rglob("*")):
			parts = path.relative_to(HERE).parts
			if path.is_file() and "__pycache__" not in parts and "lib" not in parts and path.suffix != ".pyc":
				bundle.write(path, path.relative_to(HERE).as_posix())
		bundle.write(lib, f"synthDrivers/clarus/lib/{arch}/libeci.so.1")
	print(target)


if __name__ == "__main__":
	main()
