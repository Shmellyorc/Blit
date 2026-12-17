"""Run directly with python3 tests/manual/ui_focus_paint.py BLIT SOURCE [--no-package]."""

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
        "name": "Retained Focus Paint",
        "id": "org.blit.retained-focus-paint",
        "version": "1.0.0",
        "assets": {"include": ["assets/focus.uitheme", "assets/focus.png"]},
    }), encoding="utf8")
    trace = project / "focus-paint.inp"
    trace.write_bytes(INPUT_MAGIC + mouse_frame(218, 144) * 3)
    return trace


def main():
    with tempfile.TemporaryDirectory(prefix="blit focus paint ") as directory:
        project = Path(directory)
        trace = prepare(project)
        expected = "Retained focus paint verified"
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, "main.bl") == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", "main.bl", "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
