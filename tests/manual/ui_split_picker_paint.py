"""Run directly with python3 tests/manual/ui_split_picker_paint.py BLIT SOURCE [--no-package]."""

import json
from pathlib import Path
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from blitui import BLIT, INPUT_MAGIC, PACKAGE, mouse_frame, run


PRESS = b"\x03\x01"
RELEASE = b"\x04\x01"


def split_frames(vertical):
    def sample(along, across, event=b""):
        if vertical:
            return mouse_frame(across, along, event)
        return mouse_frame(along, across, event)

    return b"".join(sample(*point) for point in (
        (80, 35), (80, 35, PRESS), (100, 35), (100, 35, RELEASE), (10, 35),
    ))


def picker_frames():
    inline = ((154, 36), (154, 36, PRESS), (154, 60), (154, 60, RELEASE), (220, 180))
    popup = ((220, 180), (140, 69), (140, 69, PRESS), (140, 95), (140, 95, RELEASE), (220, 180))
    return b"".join(mouse_frame(*point) for point in (*inline, *popup))


def prepare(project):
    (project / "assets").mkdir()
    shutil.copyfile(Path(__file__).with_suffix(".bl"), project / "main.bl")
    run(BLIT, project, "--debug-memory", "main.bl", "--", "author")
    (project / "publish.json").write_text(json.dumps({
        "name": "Split Picker Paint",
        "id": "org.blit.split-picker-paint",
        "version": "1.0.0",
        "assets": {"include": ["assets/parts.uitheme", "assets/parts.png"]},
    }), encoding="utf8")
    trace = project / "split-picker.inp"
    trace.write_bytes(INPUT_MAGIC + split_frames(False) + split_frames(True) * 2 + picker_frames())
    return trace


def main():
    with tempfile.TemporaryDirectory(prefix="blit split picker paint ") as directory:
        project = Path(directory)
        trace = prepare(project)
        expected = "Split and color picker skins verified"
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, "main.bl") == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", "main.bl", "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
