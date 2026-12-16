"""Select an immutable, qualified SDL SDK for a compatibility run."""

import argparse
from hashlib import file_digest
import json
from pathlib import Path
import re
import subprocess
import tarfile

REPO = "Shmellyorc/blit-sdl3"
TARGETS = {"linux-x64", "linux-arm64", "windows-x64", "windows-arm64", "macos-universal"}
PROFILES = {"Blit", "Full"}


def digest(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()


def download(tag, name, destination):
    subprocess.run(["gh", "release", "download", tag, "--repo", REPO, "--pattern", name,
                    "--dir", destination], check=True)
    return destination / name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tag")
    parser.add_argument("target", choices=sorted(TARGETS))
    parser.add_argument("profile", choices=sorted(PROFILES))
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    match = re.fullmatch(r"blit-sdl3-v(3\.\d+\.\d+)-r\d+", args.tag)
    if not match:
        parser.error("Expected a versioned blit-sdl3 release tag")
    metadata = json.loads(subprocess.check_output(
        ["gh", "api", f"repos/{REPO}/releases/tags/{args.tag}"], text=True
    ))
    if metadata["draft"] or metadata["prerelease"] or not metadata["immutable"]:
        parser.error("Release must be immutable and stable")

    assets = {asset["name"]: asset["digest"] for asset in metadata["assets"]}
    args.destination.mkdir(parents=True, exist_ok=True)
    evidence = download(args.tag, "release-qualification.json", args.destination)
    if assets.get(evidence.name) != "sha256:" + digest(evidence):
        parser.error("Qualification manifest does not match the published digest")
    reports = json.loads(evidence.read_text())
    candidates = {report["candidate_commit"] for report in reports}
    archives = [archive for report in reports for archive in report["archives"]]
    expected = {(target, profile) for target in TARGETS for profile in PROFILES}
    if len(candidates) != 1 or len(archives) != len(expected) or {
        (entry["target"], entry["profile"]) for entry in archives
    } != expected:
        parser.error("Release must include qualification evidence for every target and profile")
    for entry in archives:
        name = f"blit-sdl3-candidate-{entry['target']}-{entry['profile']}.tar.gz"
        if assets.get(name) != "sha256:" + entry["sha256"]:
            parser.error(f"Release digest differs from qualification for {name}")
    name = f"blit-sdl3-candidate-{args.target}-{args.profile}.tar.gz"
    archive = download(args.tag, name, args.destination)
    if assets[name] != "sha256:" + digest(archive):
        parser.error("Downloaded SDK does not match the published digest")
    with tarfile.open(archive, "r:gz") as sdk:
        sdk.extractall(args.destination, filter="data")
    (args.destination / "version.txt").write_text(match[1] + "\n")


if __name__ == "__main__":
    main()
