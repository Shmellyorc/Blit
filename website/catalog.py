"""Refresh or check the portable catalog from a locale-enabled CMake Makefiles build."""

import argparse
import hashlib
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

base = Path(__file__).resolve().parent


def fingerprint():
    digest = hashlib.sha256()
    for name in [
        "src/native.c",
        "src/static_methods.def",
        "src/bytecode.h",
        "src/types.c",
        "src/types.h",
        "src/game_value.c",
        "src/date.c",
        "src/ui.c",
        "src/ui.h",
        "src/ui_controls.def",
        "src/ui_registry.c",
        "src/ui_registry.h",
        "src/ui_style_properties.def",
        "website/catalog.c",
        "website/content/catalog.tsv",
    ]:
        digest.update((base.parent / name).read_bytes())
    return digest.hexdigest()


if "--verify-inputs" in sys.argv:
    if fingerprint() != (base / "content/catalog.sha256").read_text().strip():
        raise SystemExit("Registry inputs changed. Regenerate the verified catalog.")
    raise SystemExit(0)

parser = argparse.ArgumentParser()
parser.add_argument("build", type=Path)
parser.add_argument("--write", action="store_true")
args = parser.parse_args()
build = args.build.resolve()
link = shlex.split((build / "CMakeFiles/blit.dir/link.txt").read_text())
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "catalog"
    subprocess.run(
        [
            link[0],
            "-std=c17",
            "-I",
            base.parent / "src",
            "-x",
            "c",
            base / "catalog.c",
            "-x",
            "none",
            "-o",
            exe,
            *link[link.index("-o") + 2 :],
        ],
        cwd=build,
        check=True,
    )
    data = subprocess.check_output([exe])
assert b"locale\t" in data and b"(null)" not in data
path = base / "content/catalog.tsv"
if args.write:
    path.write_bytes(data)
    (base / "content/catalog.sha256").write_text(fingerprint() + "\n")
elif path.read_bytes() != data:
    raise SystemExit("SDK catalog changed. Regenerate and review content/catalog.tsv")
print(len(data.splitlines()), "registry records")
