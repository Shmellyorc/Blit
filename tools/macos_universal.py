"""Build a universal runtime bundle from two independently built macOS SDKs."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


def combine(intel, silicon, directory):
    version = (intel / "share/blit/sdk-version.txt").read_text(encoding="utf-8").strip()
    if version != (silicon / "share/blit/sdk-version.txt").read_text(encoding="utf-8").strip():
        raise ValueError("The macOS SDKs must have the same version")
    directory.mkdir(parents=True, exist_ok=True)
    target = directory / "macos-universal"
    if target.exists():
        raise FileExistsError(f"Choose a new target directory. {target} already exists.")
    players = [intel / "bin/blit-player", silicon / "bin/blit-player"]
    for player, machine in zip(players, ("x86_64", "arm64")):
        subprocess.run(["lipo", player, "-verify_arch", machine], check=True)
        libraries = subprocess.check_output(["otool", "-L", player], text=True).splitlines()[1:]
        for library in libraries:
            path = library.strip().split(" (", 1)[0]
            if path and not path.startswith(("/usr/lib/", "/System/Library/")):
                raise ValueError(f"Build {player} with static engine dependencies. Found {path}.")
    with tempfile.TemporaryDirectory(prefix=".blit-universal-", dir=directory) as temporary:
        work = Path(temporary) / target.name
        binary = work / "bin/blit-player"
        binary.parent.mkdir(parents=True)
        subprocess.run(["lipo", "-create", *players, "-output", binary], check=True)
        subprocess.run(["lipo", binary, "-verify_arch", "x86_64", "arm64"], check=True)
        binary.chmod(0o755)
        (work / "runtime.json").write_text(
            json.dumps({"format": 1, "version": version, "target": target.name}) + "\n", encoding="utf-8")
        for name in ("LICENSE", "THIRD_PARTY.md"):
            shutil.copy2(silicon / "share/blit" / name, work / name)
        shutil.copytree(silicon / "share/blit/licenses", work / "licenses")
        with (work / "DEPENDENCIES.txt").open("wb") as notices:
            for sdk, machine in zip((intel, silicon), ("x86_64", "arm64")):
                notices.write(f"\n--- {machine} dependencies ---\n".encode())
                notices.write((sdk / "DEPENDENCIES.txt").read_bytes())
                notices.write(b"\n")
        work.rename(target)
    print(target.resolve())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--intel-sdk", required=True, type=Path)
    parser.add_argument("--arm-sdk", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    try:
        combine(args.intel_sdk, args.arm_sdk, args.output)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
