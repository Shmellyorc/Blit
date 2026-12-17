"""Run directly with python3 tests/manual/ui_drop_focus_paint.py BLIT SOURCE [--no-package]."""

import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from blitui import BLIT, INPUT_MAGIC, PACKAGE, mouse_frame, run


def prepare(project):
    (project / "assets").mkdir()
    shutil.copyfile(Path(__file__).with_suffix(".bl"), project / "main.bl")
    run(BLIT, project, "--debug-memory", "main.bl", "--", "author")
    (project / "publish.json").write_text(json.dumps({
        "name": "Focused Drop Paint",
        "id": "org.blit.focused-drop-paint",
        "version": "1.0.0",
        "assets": {"include": ["assets/drop.uitheme", "assets/drop.png"]},
    }), encoding="utf8")
    enter_down = struct.pack("<BHHB", 1, 40, 0, 0)
    enter_up = struct.pack("<BHHB", 2, 40, 0, 0)
    rest = mouse_frame(210, 132)
    keyboard = rest * 3 + mouse_frame(210, 132, enter_down) + mouse_frame(210, 132, enter_up)
    press, release = b"\x03\x01", b"\x04\x01"
    pointer = mouse_frame(10, 10, press) + mouse_frame(100, 22) + mouse_frame(100, 22, release)
    trace = project / "drop-focus.inp"
    trace.write_bytes(INPUT_MAGIC + keyboard + pointer + rest * 6)
    return trace


def main():
    with tempfile.TemporaryDirectory(prefix="blit drop focus paint ") as directory:
        project = Path(directory)
        trace = prepare(project)
        expected = "Focused drop destinations verified"
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, "main.bl") == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", "main.bl", "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
