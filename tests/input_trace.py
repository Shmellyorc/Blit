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

file_dialog_checks = """
import fs
import input
import path
import ui

assets := path.resolve("assets")
opener := ui.button("Browse")
files := ui.filedialog("assets", extension = ".json")
folders := ui.filedialog("assets", directories = true)
root := ui.panel([opener, files, folders])
file_result := ""
file_events := 0
folder_result := ""
fn selected_file(location : string)
    assert(not ui.popup_open(files) and ui.value(files) == location)
    file_result = location
    file_events += 1
end
fn selected_folder(location : string)
    assert(not ui.popup_open(folders) and ui.value(folders) == location)
    folder_result = location
end
files.submitted.connect(selected_file)
folders.submitted.connect(selected_folder)

fn poll_dialog()
    input.poll()
    assert(ui.update(root, size = vec2(640, 480)))
end

ui.focus(opener)
ui.open_popup(files)
assert(ui.focused() == files and ui.child_count(files) == 0 and ui.child(files, 0) == nil)
assert(ui.file_dialog_location(files) == assets and ui.value(files) == nil)
poll_dialog() // Down selects the first folder before files.
poll_dialog() // Return opens the selected folder.
assert(ui.file_dialog_location(files) == path.join(assets, "sub"))
poll_dialog() // Down selects its JSON file.
poll_dialog() // Return accepts the file and restores focus.
assert(file_events == 1 and file_result == path.join(assets, "sub/nested.json"))
assert(ui.focused() == opener)

ui.open_popup(files)
assert(ui.value(files) == nil)
ui.set_file_dialog_location(files, "..")
try
    ui.set_file_dialog_location(files, "missing")
    assert(false)
catch problem
    assert(problem == "ui.set_file_dialog_location: Could not read that folder.")
end
assert(ui.file_dialog_location(files) == assets)
poll_dialog() // Shift+Tab from the list to Go.
poll_dialog() // Shift+Tab from Go to the location field.
poll_dialog() // Replace the location text with a relative UTF-8 filename.
poll_dialog() // Return accepts the typed file.
assert(file_events == 2 and file_result == path.join(assets, "café.JSON"))

ui.open_popup(files)
poll_dialog() // End selects the last matching file. A later .txt entry is filtered out.
fs.remove("assets/vanish.json")
poll_dialog() // Return sees the file has gone and keeps the dialog open.
assert(ui.popup_open(files) and ui.value(files) == nil and file_events == 2)
poll_dialog() // Clicking outside the modal is consumed.
assert(ui.popup_open(files) and ui.focused() == files)
poll_dialog() // Escape cancels without issuing a result.
assert(not ui.popup_open(files) and ui.value(files) == nil and ui.focused() == opener)

ui.open_popup(folders)
ui.activate(folders) // Choose the current folder with no selected row.
assert(folder_result == assets)
ui.open_popup(folders)
poll_dialog()
ui.activate(folders) // Choose the selected folder without entering it.
assert(folder_result == path.join(assets, "sub"))
assert(ui.focused() == opener)

ui.set_file_dialog_location(files, "sub")
ui.open_popup(files)
poll_dialog() // Click the first file row in this folder.
assert(ui.popup_open(files) and ui.value(files) == nil)
ui.activate(files)
assert(file_events == 3 and file_result == path.join(assets, "sub/nested.json"))
assert(ui.focused() == opener)
free(root)
try
    ui.filedialog("absent")
    assert(false)
catch problem
    assert(problem == "ui.filedialog: starting location must be an existing local directory")
end
try
    ui.filedialog(extension = "../json")
    assert(false)
catch problem
    assert(problem == "ui.filedialog: expected a single file extension")
end
print("FileDialog replay verified")
"""

tooltip_checks = """
import input
import time
import ui

target := ui.button("Scan")
ui.style(target, size = vec2(80, 30))
label := ui.label("Signal")
ui.style(label, size = vec2(80, 30), offset = vec2(86, 0))
focused_button := ui.button("Focus")
ui.style(focused_button, offset = vec2(170, 0))
passive_button := ui.button("Passive content")
tip := ui.tooltip(ui.hbox([ui.label("Starts a scan"), passive_button], spacing = 8))
label_tip := ui.tooltip(ui.label("Latest signal strength"))
ui.set_tooltip(target, tip, delay = 0.15)
ui.set_tooltip(label, label_tip, delay = 0)
root := ui.panel([target, label, focused_button])
presses := 0

fn activated()
    presses += 1
end

target.pressed.connect(activated)
passive_button.pressed.connect(activated)
ui.focus(focused_button)
time.set_scale(0)
assert(ui.child_count(target) == 0 and ui.parent(tip) == target)

fn poll_tip() -> bool
    input.poll()
    return ui.update(root, size = vec2(240, 140))
end

assert(not poll_tip() and not ui.popup_open(tip))
await time.wait(0.05, unscaled = true)
assert(not poll_tip() and not ui.popup_open(tip))
await time.wait(0.11, unscaled = true)
assert(not poll_tip() and ui.popup_open(tip) and ui.focused() == focused_button)
assert(ui.bounds(tip).width > 80)
ui.activate(passive_button)
assert(presses == 0 and ui.focused() == focused_button)
assert(not poll_tip() and ui.popup_open(tip))
assert(poll_tip() and not ui.popup_open(tip) and presses == 1 and ui.focused() == target)
await time.wait(0.3, unscaled = true)
poll_tip()
assert(not ui.popup_open(tip))
assert(not poll_tip() and ui.popup_open(label_tip) and ui.focused() == target)
assert(not poll_tip() and not ui.popup_open(label_tip))
assert(not poll_tip() and ui.popup_open(label_tip))
ui.style(label, visible = false)
assert(not ui.popup_open(label_tip))
ui.set_tooltip(label)
try
    ui.name(label_tip)
    assert(false)
catch problem
    assert(problem != "")
end
try
    ui.open_popup(tip)
    assert(false)
catch problem
    assert(problem == "ui.open_popup: tooltips open automatically on hover")
end
free(root)
print("Tooltip replay verified")
"""

tooltip_scene = """
import ui

owner := ui.button("Inspect")
tip := ui.tooltip(ui.label("Scene inspector"))
ui.set_tooltip(owner, tip, delay = 0)
polls := 0

export fn update(delta : float)
    polls += 1
    if polls == 2 then assert(not ui.popup_open(tip)) end
    assert(not ui.update(owner, size = vec2(100, 40)))
    assert(ui.popup_open(tip) == (polls != 2))
end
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

    assets = project / "assets"
    (assets / "sub").mkdir(parents=True)
    for name in ["café.JSON", "sub/nested.json", "vanish.json", "zz-ignore.txt"]:
        (assets / name).write_text("{}\n", encoding="utf-8")
    file_trace = project / "file-dialog.inp"

    def events(*items, position=None):
        x, y = position or (0, 0)
        return frame.pack(16666667, len(items), int(position is not None), 0, x, y, 0, 0, 0, 0) + b"".join(items)

    def key_event(code, modifiers=0, extra=b""):
        press = struct.pack("<BHHB", 1, code, modifiers, 0)
        release = struct.pack("<BHHB", 2, code, modifiers, 0)
        return events(press, extra, release) if extra else events(press, release)

    filename = "café.JSON".encode()
    text_event = struct.pack("<BH", 5, len(filename)) + filename
    down, enter, end, escape = (key_event(code) for code in (81, 40, 77, 41))
    back_tab = key_event(43, 1)
    select_all_and_type = key_event(4, 64, text_event)
    backdrop = events(b"\x03\x01", b"\x04\x01", position=(1, 1))
    first_file = events(b"\x03\x01", b"\x04\x01", position=(92, 130))
    file_trace.write_bytes(magic + down + enter + down + enter + back_tab + back_tab + select_all_and_type + enter
                           + end + enter + backdrop + escape + down + first_file)
    entry.write_text(file_dialog_checks, encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", file_trace, entry)
    assert result.stdout == "FileDialog replay verified\n" and not result.stderr, result

    tip_trace = project / "tooltip.inp"
    hover = events(position=(8, 9))
    moved = events(position=(11, 12))
    click = events(b"\x03\x01", b"\x04\x01", position=(11, 12))
    label_hover = events(position=(100, 10))
    tip_trace.write_bytes(magic + hover * 3 + moved + click + moved + label_hover + events(position=(120, 100)) + label_hover)
    entry.write_text(tooltip_checks, encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", tip_trace, entry)
    assert result.stdout == "Tooltip replay verified\n" and not result.stderr, result

    (project / "tooltip_scene.bl").write_text(tooltip_scene, encoding="utf-8")
    entry.write_text("""
import input
import scene

screen := scene.add("tooltip_scene.bl")
input.poll()
scene.update(0.016)
scene.configure(screen, input_enabled = false)
input.poll()
scene.update(0.016)
scene.configure(screen, input_enabled = true)
input.poll()
scene.update(0.016)
print("Tooltip scene verified")
""", encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", tip_trace, entry)
    assert result.stdout == "Tooltip scene verified\n" and not result.stderr, result

    bad = project / "invalid.inp"
    entry.write_text(recorded_check, encoding="utf-8")
    invalid = (exact[:-1], b"BLITNOPE" + exact[8:],
               magic + frame.pack(0, 1, 0, 0, float("inf"), 0, 0, 0, 0, 0),
               magic + frame.pack(0, 1, 0, 0, 0, 0, 0, 0, 0, 0) + b"\x05\x01\0\xff")
    for data in invalid:
        bad.write_bytes(data)
        failed = run(blit, "--replay-input", bad, entry, expected=1)
        assert "input trace" in failed.stderr
