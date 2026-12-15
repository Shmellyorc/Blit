"""Freeze a validated release manual for a future website build."""

import argparse
import json
import shutil
import subprocess
from pathlib import Path

from ui import DATA, OUT, ROOT, VERSION
from validate import validate


def snapshot(dest):
    validate()
    tag = next(
        (
            row["tag_name"]
            for row in json.loads((DATA / "releases.json").read_text())
            if row["tag_name"].lstrip("v") == VERSION and not row["prerelease"]
        ),
        None,
    )
    if not tag:
        raise SystemExit("Refresh GitHub metadata and check out a published stable revision first.")

    def git(*args):
        return subprocess.check_output(["git", *args], cwd=ROOT, text=True).strip()

    if git("rev-parse", "HEAD") != git("rev-list", "-1", "refs/tags/" + tag) or git(
        "status", "--porcelain", "--untracked-files=no", "--", ".", ":!website/content/releases.json"
    ):
        raise SystemExit("Use the clean release revision and its corresponding verified metadata.")
    target = dest / VERSION
    target.mkdir(parents=True, exist_ok=False)
    for section in ["docs", "stdlib"]:
        shutil.copytree(OUT / section / VERSION, target / section)
    shutil.copyfile(OUT / f"search-{VERSION}.json", target / "search.json")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("destination", type=Path)
    snapshot(parser.parse_args().destination)
