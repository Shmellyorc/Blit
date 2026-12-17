"""Run directly with python3 tests/manual/ui_page_skins.py BLIT SOURCE [--no-package]."""

import json
from pathlib import Path
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from blitui import BLIT, INPUT_MAGIC, PACKAGE, SOURCE, mouse_frame, run


def trace_bytes():
    press, release = b"\x03\x01", b"\x04\x01"
    over_header = (26, 17)
    outside = (200, 130)
    gesture = b"".join((
        mouse_frame(*over_header),
        mouse_frame(*over_header, press),
        mouse_frame(*outside),
        mouse_frame(*outside, release),
        mouse_frame(*over_header, press),
        mouse_frame(*over_header, release),
        mouse_frame(*outside),
    ))
    return INPUT_MAGIC + gesture * 4


def prepare(project):
    (project / "assets").mkdir()
    shutil.copyfile(Path(__file__).with_suffix(".bl"), project / "main.bl")
    shutil.copyfile(SOURCE / "tools/blitui/theme_samples.bl", project / "theme_samples.bl")
    run(BLIT, project, "--debug-memory", "main.bl", "--", "author")
    (project / "publish.json").write_text(json.dumps({
        "name": "Page Skins",
        "id": "org.blit.page-skins",
        "version": "1.0.0",
        "assets": {"include": ["assets/pages.uitheme", "assets/atlas.png"]},
    }), encoding="utf8")
    trace = project / "pages.inp"
    trace.write_bytes(trace_bytes())
    return trace


def main():
    with tempfile.TemporaryDirectory(prefix="blit page skins ") as directory:
        project = Path(directory)
        trace = prepare(project)
        expected = "Tab and fold skin states and designer parity verified"
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, "main.bl") == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", "main.bl", "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
