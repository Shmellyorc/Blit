"""Verify retained UI input against native X11 mouse and keyboard events."""

import os
from pathlib import Path
import sys
import tempfile
import time

from input_x11 import exercise


PROGRAM = r"""
import fs
import input
import system
import time
import ui
import window

choices := ["Survey", "Research"]
back := ui.button("Under", name = "back")
front := ui.button("Top", name = "front")
slider := ui.slider(0, 10, value = 2, increment = 1, name = "slider")
check := ui.checkbox("Active", name = "check")
option := ui.optionbutton(choices, name = "option")
entry := ui.textbox(name = "entry")
notes := ui.textarea(name = "notes")
clipped_button := ui.button("Clipped", name = "clipped-button")
free(choices)
ui.style(back, size = vec2(80, 22))
ui.style(front, size = vec2(80, 22), layer = 2)
ui.style(slider, size = vec2(90, 20))
ui.style(check, size = vec2(90, 20))
ui.style(option, size = vec2(90, 20))
ui.style(entry, size = vec2(90, 20))
ui.style(notes, size = vec2(90, 40))
overlap := ui.stack([back, front], name = "overlap")
ui.style(clipped_button, offset = vec2(120, 0), size = vec2(48, 16))
clipped := ui.panel(clipped_button, size = vec2(60, 16))
ui.style(clipped, clip = true)
flow := ui.vbox([overlap, slider, check, option, entry, notes], spacing = 3, name = "flow")
ui.style(flow, padding = 8)
root := ui.stack([flow, clipped], name = "root")
back = ui.find(root, "back")
front = ui.find(root, "front")
slider = ui.find(root, "slider")
check = ui.find(root, "check")
option = ui.find(root, "option")
entry = ui.find(root, "entry")
notes = ui.find(root, "notes")
clipped_button = ui.find(root, "clipped-button")
under_presses := 0
top_presses := 0
entry_submitted := 0
notes_submitted := 0
phase := 0
slider_reached_end := false

fn under_pressed()
    under_presses += 1
end

fn top_pressed()
    top_presses += 1
end

fn submit_entry(value : string)
    assert(value == "new")
    entry_submitted += 1
end

fn submit_notes(value : string)
    assert(value == "first\nsecond")
    notes_submitted += 1
end

fn enter()
    window.create(600, 570, "Blit Native UI", resizable = true, logical_width = 200, logical_height = 190)
    window.set_fps_cap(60)
    back.pressed.connect(under_pressed)
    clipped_button.pressed.connect(under_pressed)
    front.pressed.connect(top_pressed)
    entry.submitted.connect(submit_entry)
    notes.submitted.connect(submit_notes)
    fs.write_text("phase", "click-front")
end

fn advance(label : string)
    phase += 1
    fs.write_text("phase", label)
end

fn update(delta : float)
    assert(time.unscaled_elapsed() < 25, "UI fixture timed out at {phase}")
    ui.update(root)
    ui.update(root)
    assert(under_presses == 0 and top_presses <= 2)
    assert(entry_submitted <= 1 and notes_submitted <= 1)
    if phase == 0 and top_presses == 1 then
        assert(ui.focused() == front and not input.text_active())
        advance("tab-slider")
    else if phase == 1 and ui.focused() == slider then
        window.set_fps_cap(5)
        advance("drag-slider")
    else if phase == 2 then
        if input.mouse_pressed("left") then
            assert(ui.focused() == slider and ui.value(slider) < 10)
            fs.write_text("phase", "move-slider")
        else if input.mouse_down("left") and ui.value(slider) == 10 and not slider_reached_end then
            slider_reached_end = true
            fs.write_text("phase", "release-slider")
        else if input.mouse_released("left") then
            assert(slider_reached_end and ui.focused() == slider and ui.value(slider) == 10)
            window.set_fps_cap(60)
            advance("tab-check")
        end
    else if phase == 3 and ui.focused() == check then
        advance("toggle-check")
    else if phase == 4 and ui.value(check) == true then
        advance("tab-option")
    else if phase == 5 and ui.focused() == option then
        advance("choose-option")
    else if phase == 6 and ui.value(option) == 1 then
        advance("tab-entry")
    else if phase == 7 and ui.focused() == entry then
        assert(input.text_active())
        advance("compose")
    else if phase == 8 and ui.value(entry) == "café" then
        advance("cut-entry")
    else if phase == 9 and ui.value(entry) == "" then
        assert(system.get_clipboard() == "café")
        advance("paste-entry")
    else if phase == 10 and ui.value(entry) == "café" then
        advance("backspace")
    else if phase == 11 and ui.value(entry) == "caf" then
        advance("replace-entry")
    else if phase == 12 and entry_submitted == 1 then
        assert(ui.value(entry) == "new")
        advance("tab-notes")
    else if phase == 13 and ui.focused() == notes then
        assert(input.text_active())
        window.set_fps_cap(5)
        advance("type-notes")
    else if phase == 14 and notes_submitted == 1 then
        window.set_fps_cap(60)
        advance("back-tab")
    else if phase == 15 and ui.focused() == entry then
        assert(input.text_active())
        advance("back-tab-again")
    else if phase == 16 and ui.focused() == option then
        assert(not input.text_active())
        advance("resize")
    else if phase == 17 and window.size() == vec2(800, 570) then
        advance("click-resized-front")
    else if phase == 18 and top_presses == 2 then
        assert(ui.focused() == front)
        bounds := ui.bounds(clipped_button)
        click := window.to_pixels(vec2(bounds.x + 3, bounds.y + 3))
        x := convert(click.x, "int")
        y := convert(click.y, "int")
        fs.write_text("clipped-point", "{x} {y}")
        advance("click-clipped")
    else if phase == 19 and input.mouse_released("left") then
        point := input.mouse_position()
        bounds := ui.bounds(clipped_button)
        assert(point.x >= bounds.x and point.x < bounds.x + bounds.width)
        assert(point.y >= bounds.y and point.y < bounds.y + bounds.height)
        assert(ui.focused() != clipped_button)
        assert(top_presses == 2 and entry_submitted == 1 and notes_submitted == 1)
        print("native retained UI input verified")
        window.close()
    end
end

fn draw()
    ui.draw(root)
end

fn exit()
    free(root)
end
"""


def drive_ui(xdo, wait_for, directory):
    wait_for("click-front")
    window = xdo("search", "--onlyvisible", "--name", "^Blit Native UI$").splitlines()[-1]
    xdo("windowfocus", "--sync", window)
    xdo("mousemove", "--window", window, 60, 54)
    xdo("mousedown", 1)
    time.sleep(0.07)
    xdo("mouseup", 1)
    wait_for("tab-slider")
    xdo("key", "Tab")
    wait_for("drag-slider")
    xdo("mousemove", "--window", window, 90, 120)
    xdo("mousedown", 1)
    wait_for("move-slider")
    xdo("mousemove", "--window", window, 500, 220)
    wait_for("release-slider")
    xdo("mouseup", 1)
    wait_for("tab-check")
    xdo("key", "Tab")
    wait_for("toggle-check")
    xdo("key", "space")
    wait_for("tab-option")
    xdo("key", "Tab")
    wait_for("choose-option")
    xdo("key", "Right")
    wait_for("tab-entry")
    xdo("key", "Tab")
    wait_for("compose")
    xdo("type", "caf")
    xdo("key", "dead_acute", "e")
    wait_for("cut-entry")
    xdo("key", "ctrl+a", "ctrl+x")
    wait_for("paste-entry")
    xdo("key", "ctrl+v")
    wait_for("backspace")
    xdo("key", "BackSpace")
    wait_for("replace-entry")
    xdo("key", "ctrl+a")
    xdo("type", "new")
    xdo("key", "Return")
    wait_for("tab-notes")
    xdo("key", "Tab")
    wait_for("type-notes")
    xdo("type", "--delay", 0, "first")
    xdo("key", "--delay", 1, "Return")
    xdo("type", "--delay", 0, "second")
    xdo("key", "--delay", 1, "ctrl+Return")
    wait_for("back-tab")
    xdo("key", "shift+Tab")
    wait_for("back-tab-again")
    xdo("key", "shift+Tab")
    wait_for("resize")
    xdo("windowsize", window, 800, 570)
    wait_for("click-resized-front")
    xdo("mousemove", "--window", window, 160, 54)
    xdo("mousedown", 1)
    time.sleep(0.07)
    xdo("mouseup", 1)
    wait_for("click-clipped")
    x, y = (directory / "clipped-point").read_text().split()
    xdo("mousemove", "--window", window, x, y)
    xdo("mousedown", 1)
    time.sleep(0.07)
    xdo("mouseup", 1)


if __name__ == "__main__":
    binary, xvfb, xdotool, setxkbmap, xclip = sys.argv[1:]
    os.environ["PATH"] = os.pathsep.join((str(Path(xclip).resolve().parent), os.environ.get("PATH", "")))
    with tempfile.TemporaryDirectory(prefix="blit-ui-x11-") as temporary:
        directory = Path(temporary)
        exercise(binary, xvfb, xdotool, setxkbmap, directory, PROGRAM,
                 lambda xdo, wait_for, env: drive_ui(xdo, wait_for, directory), "native retained UI input verified")
