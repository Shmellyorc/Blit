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
input.bind("jump", controls, context = "menu", player = 1)
input.bind("clear", controls)
free(controls)
input.poll()
assert(input.consume_press("jump", player = 1, context = "menu"))
assert(not input.consume_press("jump", 1, "menu", 1))
input.clear_press("clear")
assert(not input.consume_press("clear", 1))
assert(input.key_pressed("Space") and input.mouse_pressed("left"))
assert(input.action_pressed("jump") and input.action_down("jump"))
assert(input.mouse_position() == vec2(27.5, 15))
assert(input.mouse_delta() == vec2(3, -2) and input.mouse_wheel() == vec2(0.25, -1))
assert(input.text() == "café")
input.poll()
assert(input.action_down("jump") and not input.action_pressed("jump"))
assert(not input.consume_press("jump"))
assert(not input.consume_press("jump", seconds = 0.016666666))
assert(input.consume_press("jump", seconds = 0.016666667))
assert(not input.consume_press("jump", 1))
assert(not input.key_pressed("Space") and input.mouse_delta() == vec2(0, 0))
assert(input.text() == "")
input.poll()
assert(input.key_released("Space") and input.mouse_released("left"))
assert(input.action_released("jump") and not input.action_down("jump"))
input.poll()
assert(input.key_down("Space"))
input.poll()
assert(not input.key_down("Space") and input.key_released("Space"))
assert(not input.consume_press("jump", 1))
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

    recorded_check = "import input\nimport time\ninput.poll()\nawait time.wait(0.025)\ninput.poll()\n"
    entry.write_text(recorded_check)
    recorded = project / "recorded.inp"
    run(blit, "--virtual-time", "--record-input", recorded, entry)
    output = recorded.read_bytes()
    assert output[:12] == magic and len(output) == 12 + 2 * frame.size, output
    assert frame.unpack_from(output, 12) == (0,) * 10
    assert frame.unpack_from(output, 12 + frame.size) == (25000000,) + (0,) * 9
    run(blit, "--virtual-time", "--replay-input", recorded, entry)

    def shortcut_frame(*edges):
        return frame.pack(16666667, len(edges), 0, 0, 0, 0, 0, 0, 0, 0) + b"".join(
            struct.pack("<BHHB", kind, key, modifiers, 0) for kind, key, modifiers in edges
        )

    # SDL scancodes 29, 22, 224 and 227 are Z, S, Left Ctrl and Left GUI.
    ctrl, gui = 0x0040, 0x0400
    shortcut_trace = project / "shortcuts.inp"
    shortcut_trace.write_bytes(
        magic
        + shortcut_frame((1, 224, ctrl), (1, 29, ctrl), (2, 29, ctrl), (2, 224, 0))
        + shortcut_frame((1, 29, 0), (2, 29, 0))
        + shortcut_frame((1, 227, gui), (1, 22, gui), (2, 22, gui), (2, 227, 0))
    )
    entry.write_text("""import input
input.poll()
assert(not input.key_down("Left Ctrl") and input.key_pressed("Z", shortcut = true))
input.poll()
assert(input.key_pressed("Z") and not input.key_pressed("Z", shortcut = true))
input.poll()
assert(not input.key_down("Left GUI") and input.key_pressed("S", shortcut = true))
print("Shortcut modifiers verified")
""", encoding="utf-8")
    assert run(blit, "--virtual-time", "--replay-input", shortcut_trace, entry).stdout == "Shortcut modifiers verified\n"

    def events(*items, position=None):
        x, y = position or (0, 0)
        return frame.pack(16666667, len(items), int(position is not None), 0, x, y, 0, 0, 0, 0) + b"".join(items)

    def key_actions(code, modifiers=0, extra=b""):
        press = struct.pack("<BHHB", 1, code, modifiers, 0)
        release = struct.pack("<BHHB", 2, code, modifiers, 0)
        return (press, extra, release) if extra else (press, release)

    def key_event(code, modifiers=0, extra=b""):
        return events(*key_actions(code, modifiers, extra))

    composition_trace = project / "composition.inp"
    marked = "日本".encode()
    marked_event = struct.pack("<BHii", 7, len(marked), 1, 1) + marked
    commit = struct.pack("<BH", 5, len(marked)) + marked
    composition_frames = events(marked_event) + events() + key_event(40, extra=commit) + key_event(40)
    composition_trace.write_bytes(b"BLITINPT\x02\0\0\0" + composition_frames)
    entry.write_text("""
import input
input.poll()
edit := input.text_editing()
assert(edit.text == "日本" and edit.start == 1 and edit.length == 1)
assert(input.text() == "")
free(edit)
input.poll()
assert(input.text() == "")
input.poll()
assert(input.text() == "日本" and input.key_pressed("Return"))
edit = input.text_editing()
assert(edit.text == "" and edit.start == -1 and edit.length == -1)
free(edit)
input.poll()
assert(input.text() == "" and input.key_pressed("Return"))
print("Composition replay verified")
""", encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", composition_trace, entry)
    assert result.stdout == "Composition replay verified\n" and not result.stderr, result
    if "--no-package" not in sys.argv:
        player = executable(run(blit, "build", "--backend", "vm", entry).stdout.strip())
        entry.unlink()
        result = run(player, "--blit-virtual-time", "--blit-replay-input", composition_trace)
        assert result.stdout == "Composition replay verified\n" and not result.stderr, result
    bad_composition = project / "bad-composition.inp"
    bad_composition.write_bytes(magic + composition_frames)
    result = run(blit, "--replay-input", bad_composition, test, expected=1)
    assert "input trace has an invalid or truncated frame" in result.stderr

    bad = project / "invalid.inp"
    entry.write_text(recorded_check, encoding="utf-8")
    invalid = (exact[:-1], b"BLITNOPE" + exact[8:],
               magic + frame.pack(0, 1, 0, 0, float("inf"), 0, 0, 0, 0, 0),
               magic + frame.pack(0, 1, 0, 0, 0, 0, 0, 0, 0, 0) + b"\x05\x01\0\xff")
    for data in invalid:
        bad.write_bytes(data)
        failed = run(blit, "--replay-input", bad, entry, expected=1)
        assert "input trace" in failed.stderr and failed.stderr.count(bad.name) == 1, failed

    (project / "overlay.bl").write_text("""import input
fn update(dt : float)
    assert(not input.consume_press("jump", 1))
    input.clear_press("jump")
end
""", encoding="utf-8")
    entry.write_text("""import input
import scene
input.bind("jump", ["key:Space"])
input.poll()
overlay := scene.add("overlay.bl", input_enabled = false)
scene.flush()
scene.update(0.01)
assert(input.consume_press("jump"))
assert(input.action_pressed("jump"))
scene.remove(overlay)
scene.flush()
print("Scene input isolation verified")
""", encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", trace, entry)
    assert result.stdout == "Scene input isolation verified\n" and not result.stderr, result
