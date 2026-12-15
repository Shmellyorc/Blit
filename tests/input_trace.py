"""Qualify recorded input through the source VM, test runner and packaged player."""

import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from publish_support import executable


tools = [Path(argument).resolve() for argument in sys.argv[1:] if argument != "--no-package"]
blit = tools[0]
env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless"}
magic = b"BLITINPT\x01\0\0\0"
frame = struct.Struct("<QHBBdddddd")

checks = """
controls := ["key:Space", "mouse:left"]
input.bind("jump", controls)
free(controls)
input.poll()
assert(input.key_pressed("Space") and input.mouse_pressed("left"))
assert(input.action_pressed("jump") and input.action_down("jump"))
assert(input.mouse_position() == vec2(27.5, 15))
assert(input.mouse_delta() == vec2(3, -2) and input.mouse_wheel() == vec2(0.25, -1))
assert(input.text() == "café")
input.poll()
assert(input.action_down("jump") and not input.action_pressed("jump"))
assert(not input.key_pressed("Space") and input.mouse_delta() == vec2(0, 0))
assert(input.text() == "")
input.poll()
assert(input.key_released("Space") and input.mouse_released("left"))
assert(input.action_released("jump") and not input.action_down("jump"))
input.poll()
assert(input.key_down("Space"))
input.poll()
assert(not input.key_down("Space") and input.key_released("Space"))
"""


def run(*args, expected=0):
    result = subprocess.run(args, cwd=project, env=env, capture_output=True, text=True, timeout=15)
    assert result.returncode == expected, result
    return result


with tempfile.TemporaryDirectory(prefix="blit-input-trace-") as temporary:
    project = Path(temporary)
    trace = project / "gameplay.inp"
    text = "café".encode()
    # SDL scancode 44 is the physical space bar.
    press = struct.pack("<BHHB", 1, 44, 0, 0)
    repeat = struct.pack("<BHHB", 1, 44, 0, 1)
    committed = struct.pack("<BH", 5, len(text)) + text
    exact = (magic + frame.pack(16666667, 3, 1, 0, 27.5, 15, 3, -2, 0.25, -1) + press + b"\x03\x01" + committed
             + frame.pack(16666667, 1, 1, 0, 27.5, 15, 0, 0, 0, 0) + repeat
             + frame.pack(16666667, 1, 0, 0, 0, 0, 0, 0, 0, 0) + b"\x06"
             + frame.pack(16666667, 1, 0, 0, 0, 0, 0, 0, 0, 0) + press)
    trace.write_bytes(exact)
    entry = project / "main.bl"
    entry.write_text('import input\n' + checks + '\nprint("Input replay verified")\n', encoding="utf-8")
    expected = "Input replay verified\n"
    assert run(blit, "--virtual-time", "--replay-input", trace, entry).stdout == expected

    test = project / "gameplay.test.bl"
    test.write_text('import input\nimport test\ntest.run("recorded gameplay", fn()\n' + checks + '\nend)\n', encoding="utf-8")
    report = json.loads(run(blit, "test", "--json", "--replay-input", trace, test).stdout)
    assert report["passed"] == 1 and report["failed"] == 0, report

    if len(tools) >= 3:
        image = project / "main.blc"
        emit, player = tools[1:3]
        run(emit, entry, image)
        assert run(player, "--virtual-time", "--replay-input", trace, "--bytecode", image).stdout == expected
    if len(tools) == 4:
        report = project / "profile.json"
        assert run(tools[3], "--virtual-time", "--replay-input", trace, "--output", report, entry).stdout == expected
        assert json.loads(report.read_text())["complete"]
    if "--no-package" not in sys.argv:
        (project / "publish.json").write_text('{"name":"Input trace","id":"org.blit.input-trace","version":"1.0.0"}')
        game = executable(run(blit, "build", "--backend", "vm", entry).stdout.strip())
        entry.unlink()
        assert run(game, "--blit-replay-input", trace).stdout == expected

    entry.write_text("import input\nimport time\ninput.poll()\nawait time.wait(0.025)\ninput.poll()\n")
    recorded = project / "recorded.inp"
    run(blit, "--virtual-time", "--record-input", recorded, entry)
    output = recorded.read_bytes()
    assert output[:12] == magic and len(output) == 12 + 2 * frame.size, output
    assert frame.unpack_from(output, 12) == (0,) * 10
    assert frame.unpack_from(output, 12 + frame.size) == (25000000,) + (0,) * 9
    run(blit, "--virtual-time", "--replay-input", recorded, entry)

    bad = project / "invalid.inp"
    invalid = (exact[:-1], b"BLITNOPE" + exact[8:],
               magic + frame.pack(0, 1, 0, 0, float("inf"), 0, 0, 0, 0, 0),
               magic + frame.pack(0, 1, 0, 0, 0, 0, 0, 0, 0, 0) + b"\x05\x01\0\xff")
    for data in invalid:
        bad.write_bytes(data)
        failed = run(blit, "--replay-input", bad, entry, expected=1)
        assert "input trace" in failed.stderr
