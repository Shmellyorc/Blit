"""Run directly with python3 tests/manual/blitui_focus_loss.py BLIT SOURCE [--no-package]."""

from pathlib import Path
import shutil
import struct
import sys
import tempfile
from unittest.mock import patch

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import blitui

run = blitui.run


def canceled_gestures(trace):
    # Reuse the measured positions from the designer and atlas fixtures.
    focus_loss = b"\x06"
    press_escape = struct.pack("<BHHB", 1, 41, 0, 0)
    release_escape = struct.pack("<BHHB", 2, 41, 0, 0)
    atlas = trace.name == "atlas-replay.inp"
    source = trace.read_bytes()
    assert source.startswith(blitui.INPUT_MAGIC)
    offset = len(blitui.INPUT_MAGIC)
    result = bytearray(blitui.INPUT_MAGIC)
    releases_to_skip = 0
    canceled = 0
    while offset < len(source):
        frame = list(blitui.INPUT_FRAME.unpack_from(source, offset))
        offset += blitui.INPUT_FRAME.size
        assert frame[1] <= 1
        event = b""
        if frame[1]:
            kind = source[offset]
            size = {1: 6, 2: 6, 3: 2, 4: 2}[kind]
            event = source[offset:offset + size]
            offset += size
        if event == press_escape:
            event = focus_loss
            canceled += 1
            releases_to_skip = 2
        elif releases_to_skip and event in (b"\x04\x01", release_escape):
            # Focus loss already releases the button, and Escape was never pressed.
            event = b""
            releases_to_skip -= 1
        elif event == (b"\x04\x01" if atlas else b"\x04\x02"):
            # An interrupted pan or atlas edit must ignore the final pointer sample.
            event = focus_loss
            frame[4] += 80
            canceled += 1
        frame[1] = int(bool(event))
        result.extend(blitui.INPUT_FRAME.pack(*frame) + event)
    assert canceled == (2 if atlas else 3) and not releases_to_skip
    trace.write_bytes(result)


def run_with_focus_loss(program, cwd, *args):
    if args[0] in ("--replay-input", "--blit-replay-input"):
        canceled_gestures(args[1])
    return run(program, cwd, *args)


def main():
    with tempfile.TemporaryDirectory(prefix="blitui focus loss ") as directory:
        stage = Path(directory)
        app = stage / "designer"
        shutil.copytree(blitui.APP, app, ignore=shutil.ignore_patterns("build"))
        for name in ("blitui", "blitui-viewport", "blitui-recovery"):
            target = "driver.bl" if name == "blitui" else name.removeprefix("blitui-") + "-driver.bl"
            shutil.copyfile(blitui.SOURCE / "tests/scripts" / (name + ".bl"), app / target)
        with patch.object(blitui, "run", run_with_focus_loss):
            blitui.replay_viewport(app, stage / "source")
            atlas = stage / "atlas"
            blitui.prepare(atlas, "theme")
            blitui.replay_atlas(app, atlas)
            if blitui.PACKAGE:
                for backend in ("vm", "jit", "aot"):
                    packaged = Path(run(blitui.BLIT, app, "build", "driver.bl", "--backend", backend).splitlines()[-1])
                    assert not list(packaged.parent.rglob("*.bl"))
                    blitui.replay_viewport(app, stage / backend, packaged=packaged)
    print("Designer focus-loss replay verified")


if __name__ == "__main__":
    main()
