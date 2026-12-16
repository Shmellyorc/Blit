"""Check that SDK executables can run without a separately installed SDL library."""

import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys


def main():
    sdk = Path(sys.argv[1])
    installed = sdk / "share/blit/licenses/sdl3.txt"
    upstream = Path(__file__).resolve().parents[2] / "licenses/sdl3.txt"
    if installed.read_text() != upstream.read_text():
        raise SystemExit("SDK must include the SDL license")
    system = platform.system()
    if system == "Windows":
        inspector = shutil.which("llvm-readobj") or str(
            Path(os.environ["ProgramFiles"]) / "LLVM/bin/llvm-readobj.exe"
        )
        command = [inspector, "--coff-imports"]
        forbidden = r"(?i)\b(?:SDL3|VCRUNTIME[^ .]*|MSVCP[^ .]*|ucrtbase)\.dll\b"
    elif system == "Darwin":
        command = ["otool", "-L"]
        forbidden = r"(?i)libSDL3[^\s]*\.dylib|SDL3\.framework"
    else:
        command = ["readelf", "-d"]
        forbidden = r"(?i)NEEDED.*libSDL3"
    suffix = ".exe" if system == "Windows" else ""
    for name in ("blit", "blit-player", "blitls", "blitfmt", "blitdbg"):
        executable = sdk / "bin" / (name + suffix)
        imports = subprocess.check_output([*command, executable], text=True)
        match = re.search(forbidden, imports)
        if match:
            raise SystemExit(f"{executable.name} imports {match[0]}")
        print(f"{executable.name}: verified dynamic dependencies")


if __name__ == "__main__":
    main()
