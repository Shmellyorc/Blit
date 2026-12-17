"""Run directly with python3 tests/manual/ui_choice_popup_paint.py BLIT SOURCE [--no-package]."""

import json
from pathlib import Path
import shutil
import struct
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from blitui import BLIT, INPUT_MAGIC, PACKAGE, mouse_frame, run


def main():
    with tempfile.TemporaryDirectory(prefix="blit choice popup paint ") as directory:
        project = Path(directory)
        program = "main.bl"
        expected = "Choice popup paint and capture verified"
        shutil.copyfile(Path(__file__).with_suffix(".bl"), project / program)
        run(BLIT, project, "--debug-memory", program, "--", "author")
        (project / "publish.json").write_text(json.dumps({
            "name": "Choice Popup Paint",
            "id": "org.blit.choice-popup-paint",
            "version": "1.0.0",
            "assets": {"include": ["choices.uitheme"]},
        }), encoding="utf8")

        press, release = b"\x03\x01", b"\x04\x01"
        down = struct.pack("<BHHB", 1, 81, 0, 0)
        up = struct.pack("<BHHB", 2, 81, 0, 0)
        # Hold the pointer still while the program moves the opener between updates.
        gesture = b"".join(mouse_frame(40, 70, event) for event in (b"", press, b"", release, press, release))
        gesture += mouse_frame(180, 150, down) + mouse_frame(180, 150, up)
        trace = project / "choice.inp"
        trace.write_bytes(INPUT_MAGIC + gesture * 2)
        assert run(BLIT, project, "--debug-memory", "--replay-input", trace, program) == expected
        if PACKAGE:
            for backend in ("vm", "jit", "aot"):
                player = Path(run(BLIT, project, "build", program, "--backend", backend).splitlines()[-1])
                assert not list(player.parent.rglob("*.bl"))
                assert run(player, player.parent, "--blit-replay-input", trace) == expected
    print(expected)


if __name__ == "__main__":
    main()
