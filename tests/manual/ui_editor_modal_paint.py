"""Run directly with python3 tests/manual/ui_editor_modal_paint.py BLIT SOURCE [--no-package]."""

import json
from pathlib import Path
import shutil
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
        "name": "Editor Modal Paint",
        "id": "org.blit.editor-modal-paint",
        "version": "1.0.0",
        "assets": {"include": ["assets/editing.uitheme", "assets/skin.png"]},
    }), encoding="utf8")
    # Move outside the modal while holding Close, then test a click entirely within Close.
    press, release = b"\x03\x01", b"\x04\x01"
    gesture = b"".join(mouse_frame(*sample) for sample in (
        (8, 8), (160, 44), (241, 44), (241, 44, press),
        (8, 8), (8, 8, release), (241, 44, press), (241, 44, release),
    ))
    trace = project / "editor-modal.inp"
    trace.write_bytes(INPUT_MAGIC + gesture * 2)
    return trace


def main():
    with tempfile.TemporaryDirectory(prefix="blit editor modal paint ") as directory:
        project = Path(directory)
        trace = prepare(project)
        expected = "Editor and modal skins verified"
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, "main.bl") == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", "main.bl", "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
