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

tooltip_imports = """
import input
import time
import ui
"""

tooltip_setup = """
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
"""

tooltip_blueprint = """
import ui

draft := {control := ui.control.PANEL, children := [
    {control := ui.control.BUTTON, refs := ["target"], properties := {
        text := "Scan", size := vec2(80, 30), tooltip_delay := 0.15
    }, tooltip := {control := ui.control.TOOLTIP, refs := ["tip"], children := [
        {control := ui.control.HBOX, properties := {spacing := 8}, children := [
            {control := ui.control.LABEL, properties := {text := "Starts a scan"}},
            {control := ui.control.BUTTON, refs := ["passive"], properties := {text := "Passive content"}}
        ]}
    ]}},
    {control := ui.control.LABEL, refs := ["label"], properties := {
        text := "Signal", size := vec2(80, 30), offset := vec2(86, 0), tooltip_delay := 0
    }, tooltip := {control := ui.control.TOOLTIP, refs := ["label_tip"], children := [
        {control := ui.control.LABEL, properties := {text := "Latest signal strength"}}
    ]}},
    {control := ui.control.BUTTON, refs := ["focused"],
     properties := {text := "Focus", offset := vec2(170, 0)}}
]}
ui.save_blueprint("assets/tooltip.ui", draft)
free(draft)
"""

tooltip_blueprint_setup = """
root := ui.load("assets/tooltip.ui")
target := root.refs.target
label := root.refs.label
focused_button := root.refs.focused
passive_button := root.refs.passive
tip := root.refs.tip
label_tip := root.refs.label_tip
"""

tooltip_checks = """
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

scrollbar_checks = """
import input
import ui

horizontal := ui.hscrollbar(0, 100, value = 50, increment = 5, arrows = true)
vertical := ui.vscrollbar(0, 100, value = 50, increment = 5, reversed = true)
ui.range_style(vertical, arrows = true)
ui.style(horizontal, size = vec2(140, 20))
ui.style(vertical, size = vec2(20, 140), offset = vec2(170, 0))
root := ui.panel([horizontal, vertical])

fn poll_range()
    input.poll()
    ui.update(root, size = vec2(210, 150))
end

poll_range()
assert(ui.value(horizontal) == 45)
poll_range()
assert(ui.value(horizontal) == 50)
poll_range()
assert(ui.value(horizontal) == 55)
poll_range()
assert(ui.value(horizontal) == 55)
poll_range()
assert(ui.value(horizontal) == 55)
poll_range()
assert(ui.value(horizontal) == 85)
poll_range()
assert(ui.value(vertical) == 55)
poll_range()
assert(ui.value(vertical) == 50)
poll_range()
assert(ui.value(vertical) == 55)
ui.range_style(horizontal, arrows = false)
poll_range()
assert(ui.value(horizontal) == 5)
free(root)
print("Scrollbar arrow and track input verified")
"""

drag_checks = """
import input
import ui

source := ui.button("Asset")
ui.style(source, size = vec2(80, 32))
target := ui.button("")
ui.style(target, size = vec2(96, 32), offset = vec2(110, 0))
hidden_target := ui.panel(size = vec2(90, 24))
clip := ui.scroll(hidden_target, size = vec2(32, 24))
ui.style(clip, offset = vec2(108, 52))
root := ui.panel([source, target, clip])
ui.layout(root, size = vec2(240, 88))
events := ""
clicks := 0
data_calls := 0
drop_count := 0
destroy_destination := false
shared := [12, 24]

fn make_payload(node : ui_node, item : any) -> any
    assert(node == source and item == nil)
    data_calls += 1
    return [12, 24]
end

fn make_preview(node : ui_node, payload : any) -> ui_node
    assert(node == source and payload[1] == 24)
    return ui.label("Asset preview")
end

fn accept(node : ui_node, payload : any, position : vec2) -> bool
    assert(node == target and payload[0] == 12)
    if destroy_destination then free(ui.detach(root, target)) end
    return position.x < 170
end

fn drop(node : ui_node, payload : any, position : vec2)
    assert(node == target and payload[1] == 24)
    try
        free(payload)
        assert(false)
    catch problem
        assert(problem == "cannot free a borrowed collection reference")
    end
    drop_count += 1
end

fn started()
    events = "{events}S"
end

fn entered()
    events = "{events}T"
end

fn exited()
    events = "{events}X"
end

fn ended(success : bool)
    if success then events = "{events}Y" else events = "{events}N" end
end

fn clicked()
    clicks += 1
end

fn frame() -> bool
    input.poll()
    return ui.update(root, size = vec2(240, 88))
end

source.drag_started.connect(started)
source.drag_ended.connect(ended)
source.pressed.connect(clicked)
target.drag_entered.connect(entered)
target.drag_exited.connect(exited)
ui.drag_source(source, make_payload, preview = make_preview)
ui.drop_target(target, accept, drop)
ui.drop_target(hidden_target, on_drop = drop)

assert(frame() and not ui.dragging())
frame()
assert(data_calls == 0)
assert(frame() and ui.dragging() and events == "ST")
assert(frame() and ui.dragging() and events == "STX")
assert(frame() and ui.dragging() and events == "STXT")
assert(frame() and not ui.dragging() and events == "STXTXY" and drop_count == 1 and clicks == 0)
assert(frame() and clicks == 1)
assert(frame() and not ui.dragging())
assert(frame() and ui.dragging())
assert(frame() and not ui.dragging() and events == "STXTXYSTXN")
frame()
assert(clicks == 1 and data_calls == 2)

assert(ui.start_drag(source))
assert(not ui.drop_at(hidden_target, position = vec2(155, 60)))
assert(events == "STXTXYSTXNSN")
assert(ui.start_drag(source) and not ui.drop_at(target, position = vec2(185, 12)))
assert(events == "STXTXYSTXNSNSTXN")
assert(ui.start_drag(source))
ui.focus(target)
assert(frame() and not ui.dragging() and drop_count == 2)
assert(ui.start_drag(source))
ui.cancel_drag()
assert(not ui.dragging())

destroy_destination = true
assert(ui.start_drag(source) and not ui.drop_at(target, position = vec2(130, 12)))
assert(not ui.dragging() and drop_count == 2)
fn get_borrowed(node : ui_node, item : any) -> any
    return shared
end
ui.drag_source(source, get_borrowed, show_preview = false)
try
    ui.start_drag(source)
    assert(false)
catch problem
    assert(problem == "ui.start_drag: a managed drag payload must be owned by the source callback")
end
assert(not ui.dragging() and shared[0] == 12)
free(shared)
spare := ui.panel(size = vec2(80, 30))
ui.style(spare, offset = vec2(110, 0))
ui.add(root, spare)
fn destroy_source(node : ui_node, payload : any, position : vec2) -> bool
    free(ui.detach(root, source))
    return true
end
ui.drag_source(source, make_payload, preview = make_preview)
ui.drop_target(spare, destroy_source, drop)
ui.layout(root, size = vec2(240, 88))
assert(ui.start_drag(source) and not ui.drop_at(spare))
assert(not ui.dragging() and drop_count == 2)
free(root)

collection := ui.listview()
ui.style(collection, size = vec2(110, 64))
receptacle := ui.label("Receipt")
ui.style(receptacle, size = vec2(90, 40), offset = vec2(120, 0))
table := ui.panel([collection, receptacle])
ui.set_items(collection, [{id := 11, text := "First"}, {id := 36, text := "Second"}], item_size = vec2(100, 22))
received := 0
fn collection_payload(node : ui_node, item : any) -> any
    return item
end
fn accept_item(node : ui_node, payload : int, position : vec2)
    received = payload
end
ui.drag_source(collection, collection_payload, show_preview = false)
ui.drop_target(receptacle, on_drop = accept_item)
ui.layout(table, size = vec2(220, 64))
assert(ui.start_drag(collection, item = 36))
ui.set_items(collection, [{id := 36, text := "Second"}, {id := 11, text := "First"}], item_size = vec2(100, 22))
assert(ui.drop_at(receptacle) and received == 36)
assert(ui.start_drag(collection, item = 11))
ui.set_items(collection, [{id := 36, text := "Second"}], item_size = vec2(100, 22))
assert(not ui.drop_at(receptacle) and received == 36)
assert(not ui.start_drag(collection, item = 11))
free(table)
print("Drag replay verified")
"""

focus_loss_drag_checks = """
import input
import ui

source := ui.button("Asset")
target := ui.button("Drop zone")
ui.style(source, size = vec2(90, 40))
ui.style(target, size = vec2(100, 40), offset = vec2(110, 0))
root := ui.panel([source, target])
clicks := 0
drops := 0
ended := 0
successful := 0

ui.drag_source(source, fn(node : ui_node, item : any) -> int return 12 end, show_preview = false)
ui.drop_target(target, on_drop = fn(node : ui_node, data : int, point : vec2) drops += 1 end)
source.pressed.connect(fn() clicks += 1 end)
source.drag_ended.connect(fn(success : bool)
    ended += 1
    if success then successful += 1 end
end)

fn frame()
    input.poll()
    ui.update(root, size = vec2(220, 44))
end

frame()
frame()
assert(ui.dragging())
frame() // The public input state still reports the release used to clear a held button.
assert(input.mouse_released("left") and not input.mouse_down("left"))
assert(not ui.dragging() and ended == 1 and successful == 0 and drops == 0, "Focus loss must cancel the drag")
frame()
frame()
assert(not ui.dragging() and clicks == 0 and ended == 1, "Focus loss must cancel the armed press")
frame()
assert(clicks == 1)
frame()
frame()
frame()
assert(not ui.dragging() and ended == 2 and successful == 1 and drops == 1 and clicks == 1)
free(root)
print("Drag focus loss replay verified")
"""

editable_drag_checks = """
import input
import ui

source := ui.button("Asset")
editor := ui.textarea("Keep")
root := ui.hbox([source, editor], spacing = 8)
ui.layout(root, size = vec2(210, 64))
ui.focus(editor)
drops := 0
submits := 0
ends := ""

fn payload(node : ui_node, item : any) -> int
    return 41
end

fn drop(node : ui_node, value : int, position : vec2)
    assert(node == editor and value == 41 and ui.text(node) == "Keep")
    drops += 1
end

editor.submitted.connect(fn(value : string) submits += 1 end)
source.drag_ended.connect(fn(success : bool)
    if success then ends = "{ends}Y" else ends = "{ends}N" end
end)
ui.drag_source(source, payload, show_preview = false)
ui.drop_target(editor, on_drop = drop)

fn frame() -> bool
    input.poll()
    return ui.update(root, size = vec2(210, 64))
end

assert(frame()) // Start composition in the editor before picking up the payload.
assert(ui.text(editor) == "Keep")
assert(ui.start_drag(source))
assert(frame() and not ui.dragging() and drops == 1, "Return must drop into the focused TextArea")
assert(ui.text(editor) == "Keep" and submits == 0 and ends == "Y")

assert(ui.start_drag(source))
frame() // A text commit and preedit during the drag leave the editor alone.
preedit := input.text_editing()
assert(preedit.text == "")
free(preedit)
assert(ui.text(editor) == "Keep" and ui.dragging())
assert(frame() and not ui.dragging(), "Escape must cancel the drag without editing")
assert(ui.text(editor) == "Keep" and drops == 1 and submits == 0 and ends == "YN")

assert(ui.start_drag(source))
assert(frame() and ui.focused() == source and ui.dragging())
assert(frame() and ui.focused() == editor and ui.dragging())
assert(frame() and not ui.dragging() and drops == 2 and ends == "YNY")
assert(frame() and ui.text(editor) == "!Keep" and submits == 0)
free(root)
print("Editable keyboard drop replay verified")
"""

collection_drop_checks = """
import input
import time
import ui

source := ui.listview()
ui.style(source, size = vec2(88, 76), padding = 0, spacing = 2)
ui.set_items(source, [{id := 11, text := "Transfer"}, {id := 21, text := "Remain"}], item_size = vec2(88, 18))
tree := ui.treeview()
ui.style(tree, size = vec2(92, 76), offset = vec2(110, 0), padding = 0, spacing = 2)
records := [{id := 100, text := "Collapsed", expanded := false}, {id := 101, text := "Child", parent := 100}]
for i in 80 then add(records, {id := 200 + i, text := "Item {i}"}) end
ui.set_items(tree, records, item_size = vec2(92, 18))
free(records)
grid := ui.gridview()
ui.style(grid, size = vec2(80, 76), offset = vec2(214, 0), padding = 0, spacing = 2)
ui.set_items(grid, [{id := 400, text := "Grid A"}, {id := 401, text := "Grid B"}], item_size = vec2(36, 18))
root := ui.panel([source, tree, grid])
picked : any = nil
insertion : any = nil
placement := ""
move_anchor := false
factories := 0
binds := 0
expansions := 0

fn row() -> ui_node
    factories += 1
    return ui.label("")
end

fn bind(node : ui_node, item : int)
    binds += 1
    ui.set_text(node, "Row {item}")
end

fn expanded(id : int)
    assert(id == 100)
    expansions += 1
end

fn get_data(view : ui_node, item : any) -> any
    picked = item
    return {source := view, id := item}
end

fn check_drop(view : ui_node, payload : any, pos : vec2, item : any, position : string) -> bool
    if move_anchor then
        ui.move_item(view, item, view)
        return true
    end
    return ui.can_move_item(payload.source, payload.id, view, item, position)
end

fn drop(view : ui_node, payload : any, pos : vec2, item : any, position : string)
    insertion = item
    placement = position
    ui.move_item(payload.source, payload.id, view, item, position)
end

ui.set_item_template(tree, row, caption = "", bind = bind)
tree.expansion_changed.connect(expanded)
ui.drag_source(source, get_data, show_preview = false)
ui.drag_source(tree, get_data, show_preview = false)
ui.drop_target(tree, check_drop, drop, expand_delay = 0.05)
ui.drop_target(grid, check_drop, drop)

fn frame()
    input.poll()
    assert(ui.update(root, size = vec2(300, 80)))
end

frame()
assert(not ui.dragging() and not ui.item_expanded(tree, 100))
await time.wait(0.016, unscaled = true)
frame()
assert(ui.dragging() and picked == 11 and not ui.item_expanded(tree, 100))
pool := factories
initial_bindings := binds
for i in 4 then
    await time.wait(0.016, unscaled = true)
    frame()
end
assert(ui.item_expanded(tree, 100) and expansions == 1)
for i in 12 then
    await time.wait(0.016, unscaled = true)
    frame()
end
assert(ui.scroll_offset(tree).y > 48 and factories == pool and binds > initial_bindings)
slot := ui.collection_drop_target(tree, vec2(130, 73))
assert(slot != nil and slot.id >= 200)
frame()
assert(not ui.dragging() and insertion == slot.id and placement == slot.position)
assert(not ui.start_drag(source, item = 11))
free(slot)
assert(ui.start_drag(tree, item = 11))
assert(ui.drop_at(grid, vec2(245, 6)) and insertion == 400 and placement == "after")
ui.layout(root, size = vec2(300, 80))
slot = ui.collection_drop_target(grid, vec2(253, 6))
assert(slot.id == 11)
free(slot)
ui.drag_source(grid, get_data, show_preview = false)
move_anchor = true
assert(ui.start_drag(grid, item = 11) and not ui.drop_at(grid, vec2(215, 4)))
assert(insertion == 400 and placement == "after")
ui.layout(root, size = vec2(300, 80))
slot = ui.collection_drop_target(grid, vec2(215, 4))
assert(slot.id == 11)
free(slot)
free(root)
print("Collection drop replay verified")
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

    assets = project / "assets"
    (assets / "sub").mkdir(parents=True)
    for name in ["café.JSON", "sub/nested.json", "vanish.json", "zz-ignore.txt"]:
        (assets / name).write_text("{}\n", encoding="utf-8")
    file_trace = project / "file-dialog.inp"

    def events(*items, position=None):
        x, y = position or (0, 0)
        return frame.pack(16666667, len(items), int(position is not None), 0, x, y, 0, 0, 0, 0) + b"".join(items)

    def key_actions(code, modifiers=0, extra=b""):
        press = struct.pack("<BHHB", 1, code, modifiers, 0)
        release = struct.pack("<BHHB", 2, code, modifiers, 0)
        return (press, extra, release) if extra else (press, release)

    def key_event(code, modifiers=0, extra=b""):
        return events(*key_actions(code, modifiers, extra))

    def commit_text(text):
        data = text.encode()
        return struct.pack("<BH", 5, len(data)) + data

    home, right, left, up = (key_actions(code) for code in (74, 79, 80, 82))
    delete = key_event(76)
    backspace = key_actions(42)
    navigation = project / "unicode-navigation.inp"
    navigation.write_bytes(magic + events(*home, *right, *key_actions(79, 1)) + events(*backspace) + delete * 4
                           + events(commit_text("é"), *left, *key_actions(76)) + events(*home, *backspace)
                           + events(*right, commit_text("ד")) + events(*home, *left, commit_text("ז"))
                           + events(*home, *(right * 4), commit_text("ג"))
                           + events(*home, *(right * 3), *up, *up, commit_text("|"))
                           + events(*home, *right, *up, *up, commit_text("|")))
    fixture = Path(__file__).with_name("scripts") / "ui_unicode_navigation.bl"
    entry.write_text(fixture.read_text(encoding="utf-8"), encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", navigation, entry)
    assert result.stdout == "Retained Unicode navigation verified\n" and not result.stderr, result
    if "--no-package" not in sys.argv:
        player = executable(run(blit, "build", "--backend", "vm", entry).stdout.strip())
        entry.unlink()
        result = run(player, "--blit-virtual-time", "--blit-replay-input", navigation)
        assert result.stdout == "Retained Unicode navigation verified\n" and not result.stderr, result

    composition_trace = project / "composition.inp"
    marked = "日本".encode()
    marked_event = struct.pack("<BHii", 7, len(marked), 1, 1) + marked
    commit = struct.pack("<BH", 5, len(marked)) + marked
    composition_frames = events(marked_event) + events() + key_event(40, extra=commit) + key_event(40)
    composition_trace.write_bytes(b"BLITINPT\x02\0\0\0" + composition_frames)
    entry.write_text("""
import input
import ui
editor := ui.textbox("Before")
ui.layout(editor)
ui.focus(editor)
submitted := 0
editor.submitted.connect(fn(value : string) submitted += 1 end)
input.poll()
assert(ui.update(editor, size = vec2(136, 32)))
assert(ui.text(editor) == "Before")
edit := input.text_editing()
assert(edit.text == "日本" and edit.start == 1 and edit.length == 1)
free(edit)
input.poll()
assert(not ui.update(editor, size = vec2(136, 32)))
assert(ui.text(editor) == "Before")
input.poll()
assert(ui.update(editor, size = vec2(136, 32)))
assert(ui.text(editor) == "Before日本" and submitted == 0)
input.poll()
assert(ui.update(editor, size = vec2(136, 32)) and submitted == 1)
free(editor)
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

    range_trace = project / "scrollbar-arrows.inp"
    press_mouse, release_mouse = b"\x03\x01", b"\x04\x01"

    def tap_range(x, y):
        return events(press_mouse, release_mouse, position=(x, y))

    range_trace.write_bytes(magic + tap_range(10, 10) + tap_range(130, 10)
                            + events(press_mouse, position=(130, 10)) + events(position=(50, 10))
                            + events(release_mouse, position=(50, 10)) + tap_range(101, 10)
                            + tap_range(180, 10) + tap_range(180, 130) + key_event(82) + tap_range(10, 10))
    entry.write_text(scrollbar_checks, encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", range_trace, entry)
    assert result.stdout == "Scrollbar arrow and track input verified\n" and not result.stderr, result
    if "--no-package" not in sys.argv:
        player = executable(run(blit, "build", "--backend", "vm", entry).stdout.strip())
        entry.unlink()
        result = run(player, "--blit-virtual-time", "--blit-replay-input", range_trace)
        assert result.stdout == "Scrollbar arrow and track input verified\n" and not result.stderr, result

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
    entry.write_text(tooltip_imports + tooltip_setup + tooltip_checks, encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", tip_trace, entry)
    assert result.stdout == "Tooltip replay verified\n" and not result.stderr, result

    prepare_tip = project / "save-tooltip.test.bl"
    prepare_tip.write_text(tooltip_blueprint, encoding="utf-8")
    run(blit, "--debug-memory", prepare_tip)
    prepare_tip.unlink()
    entry.write_text(tooltip_imports + tooltip_blueprint_setup + tooltip_checks, encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", tip_trace, entry)
    assert result.stdout == "Tooltip replay verified\n" and not result.stderr, result
    if "--no-package" not in sys.argv:
        player = executable(run(blit, "build", "--backend", "vm", entry).stdout.strip())
        (assets / "tooltip.ui").unlink()
        entry.unlink()
        result = run(player, "--blit-virtual-time", "--blit-replay-input", tip_trace)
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

    drag_trace = project / "drag.inp"
    source_press = events(b"\x03\x01", position=(9, 10))
    source_release = events(b"\x04\x01", position=(9, 10))
    target_hover = events(position=(125, 12))
    clipped_hover = events(position=(155, 60))
    target_release = events(b"\x04\x01", position=(125, 12))
    source_click = events(b"\x03\x01", b"\x04\x01", position=(9, 10))
    drag_trace.write_bytes(magic + source_press + events(position=(12, 10)) + target_hover + clipped_hover
                           + target_hover + target_release + source_click + source_press + target_hover + escape
                           + source_release + enter)
    entry.write_text(drag_checks, encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", drag_trace, entry)
    assert result.stdout == "Drag replay verified\n" and not result.stderr, result

    focus_loss_trace = project / "drag-focus-loss.inp"
    focus_loss_trace.write_bytes(magic + source_press + target_hover + events(b"\x06", position=(125, 12))
                                 + source_press + events(b"\x06", position=(9, 10)) + source_click
                                 + source_press + target_hover + target_release)
    editable_drag_trace = project / "editable-drag.inp"
    editable_drag_trace.write_bytes(b"BLITINPT\x02\0\0\0" + events(marked_event) + key_event(40, extra=commit_text("x"))
                                    + events(commit_text("y"), marked_event) + key_event(41, extra=commit_text("z"))
                                    + events(*left) + key_event(43) + key_event(88) + events(*home, commit_text("!")))
    for trace, script, expected in (
        (focus_loss_trace, focus_loss_drag_checks, "Drag focus loss replay verified\n"),
        (editable_drag_trace, editable_drag_checks, "Editable keyboard drop replay verified\n"),
    ):
        entry.write_text(script, encoding="utf-8")
        result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", trace, entry)
        assert result.stdout == expected and not result.stderr, result
        if len(tools) >= 3:
            image = trace.with_suffix(".blc")
            emit, player = tools[1:3]
            run(emit, entry, image)
            entry.unlink()
            result = run(player, "--virtual-time", "--debug-memory", "--replay-input", trace, "--bytecode", image)
            assert result.stdout == expected and not result.stderr, result

    collection_drop_trace = project / "collection-drop.inp"
    start_item = events(b"\x03\x01", position=(10, 8))
    over_branch = events(position=(130, 9))
    at_edge = events(position=(130, 73))
    drop_item = events(b"\x04\x01", position=(130, 73))
    collection_drop_trace.write_bytes(magic + start_item + over_branch * 5 + at_edge * 12 + drop_item)
    entry.write_text(collection_drop_checks, encoding="utf-8")
    result = run(blit, "--virtual-time", "--debug-memory", "--replay-input", collection_drop_trace, entry)
    assert result.stdout == "Collection drop replay verified\n" and not result.stderr, result

    bad = project / "invalid.inp"
    entry.write_text(recorded_check, encoding="utf-8")
    invalid = (exact[:-1], b"BLITNOPE" + exact[8:],
               magic + frame.pack(0, 1, 0, 0, float("inf"), 0, 0, 0, 0, 0),
               magic + frame.pack(0, 1, 0, 0, 0, 0, 0, 0, 0, 0) + b"\x05\x01\0\xff")
    for data in invalid:
        bad.write_bytes(data)
        failed = run(blit, "--replay-input", bad, entry, expected=1)
        assert "input trace" in failed.stderr
