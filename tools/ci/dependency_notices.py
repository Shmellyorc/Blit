"""Collect the license notices installed by the release dependency build."""

import argparse
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("triplet_installation", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    files = sorted((args.triplet_installation / "share").glob("*/copyright"))
    if not files:
        parser.exit(1, "No dependency notices were installed.\n")
    with args.output.open("wb") as out:
        for native in sorted((args.output.parent / "share/blit/targets").glob("linux-*/DEPENDENCIES.txt")):
            out.write(native.read_bytes())
        out.write(b"\n--- Release dependency notices from vcpkg ---\n")
        for file in files:
            out.write(f"\n--- {file.parent.name} ---\n".encode())
            out.write(file.read_bytes())
            out.write(b"\n")


if __name__ == "__main__":
    main()
