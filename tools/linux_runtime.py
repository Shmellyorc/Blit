"""Collect the native Linux player's link closure at SDK build time."""

import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


LOADERS = {"linux-x64": "/lib64/ld-linux-x86-64.so.2", "linux-arm64": "/lib/ld-linux-aarch64.so.1"}
SYSTEM = set((Path(__file__).with_name("linux-system.txt")).read_text().split())


def mappings(loader, player):
    # Only the locally built player goes through the native loader. Never run
    # a downloaded target, a game, or a foreign interpreter to inspect imports.
    result = subprocess.run([loader, "--list", player], env={"LC_ALL": "C"}, capture_output=True, text=True)
    if result.returncode or result.stderr:
        raise ValueError(f"Cannot resolve {player}: {result.stderr.strip()}")
    libraries = {}
    for line in result.stdout.splitlines():
        if " => " not in line:
            continue  # interpreter and kernel vDSO
        name, value = line.strip().split(" => ", 1)
        path = Path(value.rsplit(" (", 1)[0])
        if not path.is_absolute() or not path.is_file() or name != Path(name).name:
            raise ValueError(f"Unresolved or path-dependent runtime import: {line}")
        if name not in SYSTEM:
            libraries[name] = path.resolve(strict=True)
    return libraries


def abi_requirements(files):
    # Only version *needs* set the minimum. A bundled libstdc++ may export
    # many newer GLIBCXX versions than any of its consumers actually use.
    lines = []
    for name, path in sorted(files.items()):
        version_info = subprocess.check_output(["readelf", "-WV", path], env={"LC_ALL": "C"}, text=True)
        needs = version_info.partition("Version needs section")[2]
        versions = []
        for family in ("GLIBC", "GLIBCXX"):
            values = re.findall(r"Name: " + family + r"_([0-9.]+)\s", needs)
            if values:
                latest = max(values, key=lambda v: tuple(map(int, v.split("."))))
                versions.append(f"{family}_{latest}")
        lines.append(f"{name} {' '.join(versions) or '-'}")
    return ("\n--- Linux runtime libraries and highest symbol requirements ---\n" +
            "\n".join(lines) + "\n").encode()


def distribution_notices(paths):
    # Resolve real files (not the unversioned development symlinks) to
    # their owners. Older Debian releases can record /lib before usrmerge.
    if not paths:
        return b""
    if not shutil.which("dpkg-query"):
        raise ValueError("Supply BLIT_LINUX_NOTICES for this distribution's runtime libraries")
    candidates = {str(path): path for path in paths}
    candidates.update({str(p)[4:]: p for p in paths if str(p).startswith("/usr/lib/")})
    query = subprocess.run(["dpkg-query", "-S", *candidates], text=True, capture_output=True)
    owners = {}
    for line in query.stdout.splitlines():
        package, _, filename = line.partition(": ")
        if filename in candidates:
            owners[candidates[filename]] = package
    missing = set(paths) - owners.keys()
    if missing:
        raise ValueError(f"Supply BLIT_LINUX_NOTICES for unowned libraries: {sorted(map(str, missing))}")
    packages = sorted(set(owners.values()))
    versions = subprocess.check_output(
        ["dpkg-query", "-W", "-f=${binary:Package} ${Version} (source ${source:Package} ${source:Version})\\n",
         *packages])
    notices = bytearray(versions)
    seen = set()
    for package in packages:
        document = Path("/usr/share/doc") / package.split(":")[0] / "copyright"
        content = document.read_bytes()
        if not content.strip():
            raise ValueError(f"Missing license text for {package}")
        if content not in seen:
            notices.extend(f"\n--- {package} ---\n".encode() + content + b"\n")
            seen.add(content)
    for license_file in sorted(Path("/usr/share/common-licenses").iterdir()):
        if str(license_file).encode() in notices and license_file.read_bytes() not in seen:
            text = license_file.read_bytes()
            notices.extend(f"\n--- {license_file.name} ---\n".encode() + text + b"\n")
            seen.add(text)
    return notices


def collect(player, target, destination, notices):
    loader = LOADERS[target]
    libraries = mappings(loader, player)
    text = notices.read_bytes() if notices else distribution_notices(libraries.values())
    if libraries and not text.strip():
        raise ValueError("Missing shared library notices")
    # Use each requested SONAME as a regular file. No symlink can escape
    # the game folder, even when extracted by a platform without symlinks.
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        work = Path(temporary)
        copy = work / "blit-player"
        shutil.copy2(player, copy)
        lib = work / "lib"
        lib.mkdir()
        for name, source in libraries.items():
            shutil.copyfile(source, lib / name)
        if mappings(loader, copy) != {name: lib / name for name in libraries}:
            raise ValueError("The relocated player resolved dependencies outside its own lib directory")
        (work / "DEPENDENCIES.txt").write_bytes(
            abi_requirements({"blit-player": copy, **libraries}) + text)
        copy.unlink()
        destination.mkdir(exist_ok=True)
        previous = destination / "lib"
        if previous.exists():
            previous.rename(work / "previous")
        lib.rename(previous)
        (work / "DEPENDENCIES.txt").replace(destination / "DEPENDENCIES.txt")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("player", type=Path)
    parser.add_argument("target", choices=LOADERS)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--notices", type=Path)
    args = parser.parse_args()
    try:
        collect(args.player.resolve(), args.target, args.destination.resolve(), args.notices)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")
