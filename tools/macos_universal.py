"""Build a universal runtime or SDK from two thin macOS SDKs."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile


def join_architectures(intel, silicon, destination):
    subprocess.run(["lipo", "-create", intel, silicon, "-output", destination], check=True)
    subprocess.run(["lipo", destination, "-verify_arch", "x86_64", "arm64"], check=True)


def combine_binary(intel, silicon, destination):
    for binary, machine in ((intel, "x86_64"), (silicon, "arm64")):
        subprocess.run(["lipo", binary, "-verify_arch", machine], check=True)
        libraries = subprocess.check_output(["otool", "-L", binary], text=True).splitlines()[1:]
        for library in libraries:
            path = library.strip().split(" (", 1)[0]
            if path and not path.startswith(("/usr/lib/", "/System/Library/")):
                raise ValueError(f"Build {binary} with static engine dependencies. Found {path}.")
    join_architectures(intel, silicon, destination)
    destination.chmod(0o755)


def build_runtime(intel, silicon, runtime, version):
    (runtime / "bin").mkdir(parents=True)
    combine_binary(intel / "bin/blit-player", silicon / "bin/blit-player", runtime / "bin/blit-player")
    (runtime / "runtime.json").write_text(
        json.dumps({"format": 1, "version": version, "target": "macos-universal"}) + "\n", encoding="utf-8")
    for name in ("LICENSE", "THIRD_PARTY.md"):
        shutil.copy2(silicon / "share/blit" / name, runtime / name)
    shutil.copytree(silicon / "share/blit/licenses", runtime / "licenses")
    with (runtime / "DEPENDENCIES.txt").open("wb") as notices:
        for sdk, machine in ((intel, "x86_64"), (silicon, "arm64")):
            notices.write(f"\n--- {machine} dependencies ---\n".encode())
            notices.write((sdk / "DEPENDENCIES.txt").read_bytes())
            notices.write(b"\n")


def build_sdk(intel, silicon, sdk, version):
    intel_tools = {tool.name for tool in (intel / "bin").iterdir()}
    silicon_tools = {tool.name for tool in (silicon / "bin").iterdir()}
    if intel_tools != silicon_tools:
        raise ValueError("Both macOS SDKs must contain the same tools")
    shutil.copytree(silicon, sdk)
    runtime = sdk / "share/blit/targets/macos-universal"
    build_runtime(intel, silicon, runtime, version)
    shutil.copy2(runtime / "bin/blit-player", sdk / "bin/blit-player")
    for name in sorted(intel_tools - {"blit-player"}):
        combine_binary(intel / "bin" / name, silicon / "bin" / name, sdk / "bin" / name)
    # lipo changes the executable bytes after the thin SDKs were installed.
    manifest = sdk / "share/blit/sdk-tools.sha256"
    if manifest.exists():
        manifest.write_text("".join(
            f"{hashlib.sha256((sdk / 'bin' / name).read_bytes()).hexdigest()}  bin/{name}\n"
            for name in ("blit", "blitls", "blitdbg", "blitprof", "blitfmt")), encoding="utf-8")
    intel_libs = {path.relative_to(intel) for path in (intel / "lib").rglob("*.a")}
    silicon_libs = {path.relative_to(silicon) for path in (silicon / "lib").rglob("*.a")}
    if intel_libs != silicon_libs:
        raise ValueError("Both macOS SDKs must contain the same static libraries")
    for library in sorted(intel_libs):
        join_architectures(intel / library, silicon / library, sdk / library)
    shutil.copy2(runtime / "DEPENDENCIES.txt", sdk / "DEPENDENCIES.txt")


def combine(intel, silicon, directory, sdk=False):
    version = (intel / "share/blit/sdk-version.txt").read_text(encoding="utf-8").strip()
    if version != (silicon / "share/blit/sdk-version.txt").read_text(encoding="utf-8").strip():
        raise ValueError("The macOS SDKs must have the same version")
    directory.mkdir(parents=True, exist_ok=True)
    target = directory / ("sdk" if sdk else "macos-universal")
    if target.exists():
        raise FileExistsError(f"Choose a new output directory. {target} already exists.")
    with tempfile.TemporaryDirectory(prefix=".blit-universal-", dir=directory) as temporary:
        work = Path(temporary) / target.name
        builder = build_sdk if sdk else build_runtime
        builder(intel, silicon, work, version)
        work.rename(target)
    print(target.resolve())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--intel-sdk", required=True, type=Path)
    parser.add_argument("--arm-sdk", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--sdk", action="store_true", help="include the universal SDK tools and installed runtime")
    args = parser.parse_args()
    try:
        combine(args.intel_sdk, args.arm_sdk, args.output, sdk=args.sdk)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
