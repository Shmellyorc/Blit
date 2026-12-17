"""Run directly with python3 tests/manual/ui_range_axis_paint.py BLIT SOURCE [--no-package]."""

import json
from pathlib import Path
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from blitui import BLIT, INPUT_MAGIC, PACKAGE, SOURCE, mouse_frame, run


def along(vertical, position, event):
    x, y = (10, position) if vertical else (position, 10)
    return mouse_frame(x, y, event)


def trace_bytes():
    press, release = b"\x03\x01", b"\x04\x01"
    slider = [(90, b""), (90, press), (60, release), (60, press), (124, release)]
    def scrollbar(vertical):
        track = 90 if vertical else 25
        return [
            (10, b""), (10, press), (10, release), (110, b""), (110, press), (110, release),
            (90, b""), (track, press), (60, release), (60, press), (124, release),
        ]
    return (INPUT_MAGIC + mouse_frame(20, 20)
            + b"".join(along(vertical, position, event)
                       for vertical in (True, True, False) for position, event in slider)
            + b"".join(along(vertical, position, event)
                       for vertical in (False, True) for position, event in scrollbar(vertical)))


def main():
    with tempfile.TemporaryDirectory(prefix="blit range axis paint ") as directory:
        project = Path(directory)
        (project / "assets").mkdir()
        shutil.copyfile(SOURCE / "tests/scripts/ui_range_skins.bl", project / "author.bl")
        run(BLIT, project, "--debug-memory", "author.bl", "--", "author")
        shutil.copyfile(Path(__file__).with_suffix(".bl"), project / "main.bl")
        (project / "publish.json").write_text(json.dumps({
            "name": "Range Axis Paint",
            "id": "org.blit.range-axis-paint",
            "version": "1.0.0",
            "assets": {"include": ["assets/ranges.uitheme", "assets/range.png"]},
        }), encoding="utf8")
        trace = project / "range.inp"
        trace.write_bytes(trace_bytes())
        expected = "Range axis and relayout skins verified"
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, "main.bl") == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", "main.bl", "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
