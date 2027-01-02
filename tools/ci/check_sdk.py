"""Check that SDK executables can run without a separately installed SDL library."""

import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys


def windows_inspector():
    llvm = shutil.which("llvm-readobj") or Path(os.environ["ProgramFiles"]) / "LLVM/bin/llvm-readobj.exe"
    if Path(llvm).is_file():
        return [llvm, "--coff-imports"]
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    tools = subprocess.check_output(
        [vswhere, "-latest", "-products", "*", "-find", r"VC\Tools\MSVC\**\dumpbin.exe"],
        text=True,
    ).splitlines()
    if not tools:
        raise SystemExit("Windows SDK verification requires llvm-readobj or MSVC dumpbin")
    host = "hostarm64" if platform.machine().lower() == "arm64" else "hostx64"
    dumpbin = next((tool for tool in tools if host in tool.lower()), tools[0])
    return [dumpbin, "/dependents"]


def check_players(sdk, suffix):
    markers = (b"Blit player runtime level 2 (string addition)", b"Blit player runtime level 3 (scene inspection)")
    players = [sdk / "bin" / ("blit-player" + suffix)]
    for bundle in (sdk / "share/blit/targets").glob("*"):
        if not bundle.is_dir():
            continue
        if bundle.name.startswith("web-"):
            names = ["blit-player.wasm", "low/blit-player.wasm", "high/blit-player.wasm"]
            if bundle.name == "web-wasm64":
                names.append("maximum/blit-player.wasm")
        elif bundle.name.startswith("windows-"):
            names = ["blit-player.exe", "blit-player-gui.exe"]
        else:
            names = ["blit-player"]
        players.extend(bundle / "bin" / name for name in names)
    for player in players:
        minimum = 2 if "macos-universal" in player.parts else 1
        data = player.read_bytes()
        for marker in markers:
            if data.count(marker) < minimum:
                raise SystemExit(f"{player} lacks {marker.decode()}")
    print(f"Verified runtime levels 2 and 3 in {len(players)} players")


def main():
    sdk = Path(sys.argv[1])
    installed = sdk / "share/blit/licenses/sdl3.txt"
    upstream = Path(__file__).resolve().parents[2] / "licenses/sdl3.txt"
    if installed.read_text() != upstream.read_text():
        raise SystemExit("SDK must include the SDL license")
    system = platform.system()
    if system == "Windows":
        command = windows_inspector()
        forbidden = r"(?i)\b(?:SDL3|VCRUNTIME[^ .]*|MSVCP[^ .]*|MSVCRT|ucrtbase|api-ms-win-crt-[^ .]*)\.dll\b"
    elif system == "Darwin":
        command = ["otool", "-L"]
        forbidden = r"(?i)libSDL3[^\s]*\.dylib|SDL3\.framework"
    else:
        command = ["readelf", "-d"]
        forbidden = r"(?i)NEEDED.*libSDL3"
    suffix = ".exe" if system == "Windows" else ""
    check_players(sdk, suffix)
    for name in ("blit", "blit-player", "blitls", "blitfmt", "blitdbg", "blitprof"):
        executable = sdk / "bin" / (name + suffix)
        imports = subprocess.check_output([*command, executable], text=True)
        match = re.search(forbidden, imports)
        if match:
            raise SystemExit(f"{executable.name} imports {match[0]}")
        if system == "Darwin":
            headers = subprocess.check_output(["otool", "-l", executable], text=True)
            targets = re.findall(r"(?m)^\s*minos (\d+\.\d+)", headers)
            if not targets or set(targets) != {"13.0"}:
                raise SystemExit(f"{executable.name} has unexpected macOS deployment targets: {targets}")
        print(f"{executable.name}: verified dynamic dependencies")


if __name__ == "__main__":
    main()
