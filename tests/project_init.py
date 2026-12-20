import json
from pathlib import Path
import subprocess
import sys
import tempfile


BLIT = Path(sys.argv[1]).resolve()
SCHEMA = sys.argv[2]


def command(*arguments, expected=0, cwd=None):
    result = subprocess.run([BLIT, *arguments], cwd=cwd, capture_output=True, timeout=8)
    assert result.returncode == expected, result
    return result


with tempfile.TemporaryDirectory() as name:
    root = Path(name)
    destination = root / "Maze ζ Runner"
    command("new", destination)
    files = {"main.bl", "blit.project", "assets"}
    assert {file.name for file in destination.iterdir()} == files
    manifest = json.loads((destination / "blit.project").read_text(encoding="utf-8"))
    assert manifest == {
        "$schema": SCHEMA,
        "name": "Maze ζ Runner", "id": "com.blit.maze-runner", "version": "1.0.0", "entry": "main.bl",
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
