"""Run directly with python3 tests/manual/ui_line_selection.py BLIT SOURCE [--no-package]."""

import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from blitui import BLIT, PACKAGE, run


def frame(count, events):
    return struct.pack("<QHBBdddddd", 16666667, count, 0, 0, 0, 0, 0, 0, 0, 0) + events


def key(code, modifiers=0):
    return frame(2, struct.pack("<BHHB", 1, code, modifiers, 0) + struct.pack("<BHHB", 2, code, modifiers, 0))


def preedit(text, cursor=0, length=0):
    return frame(1, struct.pack("<BHii", 7, len(text), cursor, length) + text)


def trace_bytes():
    home, backspace = key(74), key(42)
    extend_left, extend_right, select_all = key(80, 1), key(79, 1), key(4, 0x40)
    # Reach the logical end of the mixed line through its RTL run, then select through the empty line.
    mixed_break = key(80) * 3 + key(81, 1) + backspace
    left_to_right = home + extend_left + backspace
    right_to_left = home + extend_right + backspace
    select_break = left_to_right * 5 + mixed_break + right_to_left * 2 + left_to_right
    empty_and_patch = select_all + backspace + home + extend_left * 2
    composition_break = preedit(b"M\nB", 1, 1) + preedit(b"")
    commit = frame(1, struct.pack("<BH", 5, 2) + b"76")
    editor = select_all + preedit(b"67", 0, 1) + commit
    return b"BLITINPT\x02\0\0\0" + select_break + empty_and_patch + composition_break + editor * 3 + key(40)


def prepare(project):
    (project / "assets").mkdir()
    shutil.copyfile(Path(__file__).with_suffix(".bl"), project / "main.bl")
    run(BLIT, project, "--debug-memory", "main.bl", "--", "author")
    (project / "publish.json").write_text(json.dumps({
        "name": "Line Selection",
        "id": "org.blit.line-selection",
        "version": "1.0.0",
        "assets": {"include": ["assets/editor.uitheme", "assets/strokes.png"]},
    }), encoding="utf8")
    trace = project / "line-selection.inp"
    trace.write_bytes(trace_bytes())
    return trace


def main():
    with tempfile.TemporaryDirectory(prefix="blit line selection ") as directory:
        project = Path(directory)
        trace = prepare(project)
        expected = "Text line selections and editor skins verified"
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, "main.bl") == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", "main.bl", "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
