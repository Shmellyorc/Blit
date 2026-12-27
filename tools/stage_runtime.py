"""Stage an installed SDK's player and its redistributable dependencies."""

import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


BROWSER_TARGETS = ("web-wasm32", "web-wasm64")
TARGETS = ("linux-x64", "linux-arm64", "windows-x64", "windows-arm64", "macos-universal") + BROWSER_TARGETS
BROWSER_FILES = ("index.html", "blit-web.css", "blit-web.js", "blit-player.js", "blit-player.wasm", "blit-unicode.dat.gz")


def library_pattern(target):
    if target.startswith("windows-"):
        return r"(?i)[^.].*\.dll"
    if target.startswith("linux-"):
        return r"[^.].*\.so(?:\..+)?"
    return r"[^.].*\.dylib"


def stage(top):
    source = top.sdk / "share" / "blit" / "targets" / top.target
    descriptor = json.loads((source / "runtime.json").read_text(encoding="utf-8"))
    if descriptor.get("target") != top.target or descriptor.get("format") != 1:
        raise ValueError(f"Invalid runtime descriptor in {source}")

    if top.target in BROWSER_TARGETS:
        if top.libraries:
            raise ValueError("The browser runtime cannot ship native shared libraries")
        players = BROWSER_FILES
    else:
        players = ("blit-player.exe", "blit-player-gui.exe") if top.target.startswith("windows-") else ("blit-player",)
    for player in players:
        binary = source / "bin" / player
        if not binary.is_file():
            raise ValueError(f"Missing installed runtime player {binary}")
    libraries = sorted(top.libraries.iterdir()) if top.libraries else []
    if libraries and not top.notices:
        raise ValueError("Pass --notices with the license notices for the bundled libraries")
    if top.notices and (not top.notices.is_file() or not top.notices.stat().st_size):
        raise ValueError("The dependency notices file must exist and contain text")
    for library in libraries:
        if not library.is_file() or not re.fullmatch(library_pattern(top.target), library.name):
            raise ValueError(f"Unexpected runtime library {library}")
    elf_editor = top.patchelf or shutil.which("patchelf")
    relocate_elf = bool(libraries) and top.target.startswith("linux-")
    if relocate_elf and not elf_editor:
        raise ValueError("A Linux bundle with shared libraries requires patchelf to set their relative search paths")

    top.output.mkdir(parents=True, exist_ok=True)
    destination = top.output / top.target
    if destination.exists():
        raise FileExistsError(f"Choose a new bundle directory. {destination} already exists.")
    with tempfile.TemporaryDirectory(prefix=".blit-runtime-", dir=top.output) as temporary:
        work = Path(temporary) / top.target
        shutil.copytree(source, work)
        if libraries:
            target_libs = work / "lib"
            target_libs.mkdir(exist_ok=True)
            for library in libraries:
                shipped = target_libs / library.name
                if shipped.exists():
                    if shipped.read_bytes() != library.read_bytes():
                        raise ValueError(f"Conflicting runtime library {library.name}")
                    continue
                shutil.copyfile(library, shipped)
                if relocate_elf:
                    subprocess.run([elf_editor, "--force-rpath", "--set-rpath", "$ORIGIN", shipped], check=True)
        if top.notices:
            notices = work / "DEPENDENCIES.txt"
            extra = top.notices.read_bytes()
            if not notices.is_file() or extra not in notices.read_bytes():
                with notices.open("ab") as output:
                    output.write(b"\n")
                    output.write(extra)
        work.rename(destination)
    print(destination.resolve())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True, help="Blit CMake installation prefix")
    parser.add_argument("--target", choices=TARGETS, required=True)
    parser.add_argument("--output", type=Path, required=True, help="directory that will contain the target bundle")
    parser.add_argument("--libraries", type=Path, help="optional directory of redistributable DLLs or shared libraries")
    parser.add_argument("--notices", type=Path, help="complete notices for --libraries")
    parser.add_argument("--patchelf", type=Path, help="path to the ELF editor for Linux shared libraries")
    top = parser.parse_args()
    try:
        stage(top)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
