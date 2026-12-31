import json
from pathlib import Path
import shutil
import subprocess
import sys

from publish_support import executable, temporary_output


BLIT = Path(sys.argv[1]).resolve()
SCHEMA = "https://raw.githubusercontent.com/Shmellyorc/Blit/main/schemas/blit.project.schema.json"
assert sys.argv[2] == SCHEMA, sys.argv[2]
PACKAGE = {"embedded": False, "compression": True, "encryption": False}


def command(*arguments, expected=0, cwd=None):
    result = subprocess.run([BLIT, *arguments], cwd=cwd, capture_output=True, timeout=8)
    assert result.returncode == expected, result
    return result


with temporary_output("blit-init-") as name:
    root = Path(name)
    destination = root / "Maze ζ Runner"
    command("new", destination)
    files = {"main.bl", "blit.project", "assets"}
    assert {file.name for file in destination.iterdir()} == files
    manifest = json.loads((destination / "blit.project").read_text(encoding="utf-8"))
    assert manifest == {
        "$schema": SCHEMA,
        "name": "Maze ζ Runner", "id": "com.blit.maze-runner", "version": "1.0.0", "entry": "main.bl",
        "package": PACKAGE,
    }, manifest
    assert (destination / "assets").is_dir()
    command("--check", destination / manifest["entry"])
    contents = {file.name: file.read_bytes() for file in destination.iterdir() if file.is_file()}
    command("new", destination, expected=1)
    command("init", cwd=destination)
    assert {file.name: file.read_bytes() for file in destination.iterdir() if file.is_file()} == contents

    prepared = root / "existing"
    prepared.mkdir()
    (prepared / "main.bl").write_text('print("original")\n', encoding="utf-8")
    (prepared / "assets").mkdir()
    (prepared / "assets" / "keep.txt").write_text("keep", encoding="utf-8")
    command("init", prepared)
    assert command(prepared / "main.bl").stdout.replace(b"\r\n", b"\n") == b"original\n"
    assert (prepared / "assets" / "keep.txt").read_bytes() == b"keep"
    initialized = json.loads((prepared / "blit.project").read_text(encoding="utf-8"))
    assert initialized["entry"] == "main.bl" and initialized["$schema"] == SCHEMA
    assert initialized["package"] == PACKAGE

    # Thin macOS builds run the package replay after Universal assembly.
    projects = () if "--scaffold-only" in sys.argv[3:] else (destination, prepared)
    for project in projects:
        # Keep both starter manifests unedited so discovery finds the asset.
        (project / "assets" / "level.txt").write_bytes(b"first level")
        (project / "main.bl").write_text(
            'import fs\nassert(fs.read_text("assets/level.txt") == "first level")\nprint("loaded")\n',
            encoding="utf-8")
        artifact = Path(command("build", "--backend", "vm", cwd=project).stdout.decode().strip())
        moved = root / (project.name + " relocated")
        artifact.parent.rename(moved)
        shutil.rmtree(project)
        game = moved / artifact.name
        pack = moved / (game.name + ".blpk")
        assert pack.is_file() and not list(moved.rglob("level.txt"))
        result = subprocess.run([executable(game)], cwd=root, capture_output=True, timeout=15)
        assert result.returncode == 0 and result.stdout.splitlines() == [b"loaded"], result
        pack.unlink()
        assert subprocess.run([executable(game)], cwd=root, capture_output=True, timeout=15).returncode != 0

    custom = root / "custom"
    custom.mkdir()
    original = b'{ "$schema": "./custom.schema.json", "name": "Existing" }\n'
    (custom / "blit.project").write_bytes(original)
    command("init", custom)
    assert (custom / "blit.project").read_bytes() == original

    legacy = root / "legacy"
    legacy.mkdir()
    old = legacy / "publish.json"
    settings = b'{ "package": { "embedded": true, "compression": false } }\n'
    old.write_bytes(settings)
    command("init", legacy, expected=1)
    assert old.read_bytes() == settings and not (legacy / "blit.project").exists()
    current = legacy / "blit.project"
    current.write_bytes(settings)
    command("init", legacy)
    assert current.read_bytes() == old.read_bytes() == settings

    conflict = root / "conflict"
    conflict.mkdir()
    (conflict / "assets").write_bytes(b"protected")
    command("init", conflict, expected=1)
    assert (conflict / "assets").read_bytes() == b"protected"
    assert {file.name for file in conflict.iterdir()} == {"assets"}

    concurrent = root / "concurrent"
    concurrent.mkdir()
    with subprocess.Popen([BLIT, "init", concurrent], stdout=subprocess.PIPE, stderr=subprocess.PIPE) as a:
        with subprocess.Popen([BLIT, "init", concurrent], stdout=subprocess.PIPE, stderr=subprocess.PIPE) as b:
            for process in (a, b):
                _, errors = process.communicate(timeout=8)
                assert process.returncode == 0 and not errors, errors
    assert {file.name for file in concurrent.iterdir()} == files
    command("--check", concurrent / "main.bl")

print("Project scaffolding, compilation, preservation and concurrent initialization verified")
