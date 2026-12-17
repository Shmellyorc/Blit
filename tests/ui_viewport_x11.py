"""Read the independently scaled surfaces from the X11 drawable and drive real SDL input."""

from pathlib import Path
import sys
import tempfile
import time

from PIL import ImageGrab

from input_x11 import exercise


PROGRAM = """import canvas
import draw
import fs
import image
import input
import time
import ui
import window

fn colored(size : vec2, offset : vec2, color : color) -> ui_node
    node := ui.panel(size = size)
    ui.style(node, offset = offset)
    ui.paint(node, background = color)
    return node
end

pixel := colored(vec2(1, 1), vec2(8, 8), #00ff00)
alpha_pixel := colored(vec2(1, 1), vec2(9, 8), #ff000080)
atlas := image.create(8, 4, #ff00ff)
for x in 2..6 then
    for y in 0..4 then image.set_pixel(atlas, x, y, #00ff00) end
end
tile := image.slice(atlas, 2, 0, 4, 4)
icon := ui.texturebutton(tile, mode = ui.image_mode.CENTER)
ui.style(icon, size = vec2(10, 10), offset = vec2(20, 8))
patch := ui.ninepatch(tile, 1)
ui.style(patch, size = vec2(10, 10), offset = vec2(40, 8))
free(tile)
free(atlas)
target := ui.button("Drop", name = "drop")
source := ui.button("Drag", name = "drag")
button := ui.button("Click", name = "click")
ui.style(button, size = vec2(80, 30), offset = vec2(250, 40))
ui.style(source, size = vec2(64, 26), offset = vec2(250, 85))
ui.style(target, size = vec2(64, 26), offset = vec2(320, 85))
scroll := ui.scroll(colored(vec2(100, 150), vec2(0, 0), #ffa000), size = vec2(60, 40), padding = 0, name = "scroll")
ui.style(scroll, offset = vec2(400, 100))
root := ui.stack([pixel, alpha_pixel, icon, patch, target, source, button, scroll])
marker := ui.panel(colored(vec2(4, 4), vec2(52, 50), #00ff00))
target = ui.find(root, "drop")
source = ui.find(root, "drag")
button = ui.find(root, "click")
scroll = ui.find(root, "scroll")
clicks := 0
drops := 0

fn click()
    assert(input.mouse_position() == vec2(65, 12.5))
    clicks += 1
end

fn pickup(node : ui_node, item : any) -> string
    return "test payload"
end

fn accepts(node : ui_node, payload : string, point : vec2) -> bool
    return payload == "test payload"
end

fn drop(node : ui_node, payload : string, point : vec2)
    assert(node == target and payload == "test payload" and point == vec2(340, 95))
    assert(input.mouse_position() == vec2(85, 23.75))
    drops += 1
end

fn paint(layer : any)
    draw.clear(#0000ff)
    draw.pixel(vec2(0, 0), #ff00ff)
    if layer != nil then ui.draw(layer) end
    window.present()
end

fn wait_ack(stage : string, layer : any)
    paint(layer)
    fs.write_text("phase", stage)
    for not fs.exists("{stage}.ack") then
        await time.wait(0.01)
        assert(window.poll())
    end
end

fn wait_size(size : vec2)
    deadline := time.unscaled_elapsed() + 5
    for window.pixel_size() != size then
        await time.wait(0.01)
        assert(window.poll() and time.unscaled_elapsed() < deadline, "wanted {size}, got {window.pixel_size()}")
    end
end

window.create(1280, 720, "Blit Independent UI", 160, 90, scale = window.scale.PIXEL_PERFECT)
assert(window.set_borderless(true))
assert(window.set_position(vec2(0, 0)))
ui.set_viewport(640, 360, scale = window.scale.PIXEL_PERFECT)
button.pressed.connect(click)
ui.drag_source(source, pickup)
ui.drop_target(target, accepts, drop)
await wait_ack("nearest", root)

fs.write_text("phase", "input")
deadline := time.unscaled_elapsed() + 8
input_stage := 0
for clicks < 1 or drops < 1 or ui.scroll_offset(scroll).y == 0 then
    await time.wait(0.01)
    assert(window.poll() and time.unscaled_elapsed() < deadline)
    ui.update(root)
    paint(root)
    if clicks == 1 and input_stage == 0 then
        input_stage = 1
        fs.write_text("phase", "clicked")
    else if input_stage == 1 and input.mouse_pressed("left") then
        assert(input.mouse_position() == vec2(64.5, 23.75))
        input_stage = 2
        fs.write_text("phase", "drag-pressed")
    else if input_stage == 2 and ui.dragging() then
        assert(input.mouse_down("left") and input.mouse_position() == vec2(85, 23.75))
        input_stage = 3
        fs.write_text("phase", "drag-active")
    else if drops == 1 and input_stage == 3 then
        input_stage = 4
        fs.write_text("phase", "dropped")
    end
end
assert(clicks == 1 and drops == 1)
await wait_ack("empty-frame", nil)

choice := ui.optionbutton(["First", "Second", "Third"], dropdown = true)
ui.style(choice, size = vec2(100, 28), offset = vec2(1375, 762))
ui.skin_part(choice, ui.part.ITEM, #1fc3e5)
choices := ui.panel(choice)
ui.set_viewport(1600, 900, scale = window.scale.NONE)
ui.update(choices)
ui.activate(choice)
await wait_ack("cropped-choice", choices)
fs.write_text("phase", "cropped-choice-input")
deadline = time.unscaled_elapsed() + 6
for ui.value(choice) == 0 then
    await time.wait(0.01)
    assert(window.poll() and time.unscaled_elapsed() < deadline)
    ui.update(choices)
    paint(choices)
    if input.mouse_pressed("left") then fs.write_text("phase", "cropped-choice-pressed") end
end
assert(ui.value(choice) == 2)
free(choices)

keyboard_source := ui.button("Source")
ui.style(keyboard_source, offset = vec2(200, 120), size = vec2(70, 24))
keyboard_target := ui.button("")
ui.style(keyboard_target, offset = vec2(1384, 695), size = vec2(112, 48))
ui.skin_part(keyboard_target, ui.part.BACKGROUND, #1fc3e5)
ui.skin_part(keyboard_target, ui.part.FOCUS, #00000000)
keyboard_root := ui.panel([keyboard_source, keyboard_target])
keyboard_dropped := false
ui.drag_source(keyboard_source, pickup, show_preview = false)
ui.drop_target(keyboard_target, accepts, fn (node : ui_node, payload : string, point : vec2)
    assert(node == keyboard_target and payload == "test payload")
    assert(point == vec2(1412, 719), "Keyboard confirmation must pick the visible center of the target")
    keyboard_dropped = true
end)
ui.layout(keyboard_root, size = vec2(1600, 900))
assert(ui.start_drag(keyboard_source))
ui.focus(keyboard_target)
await wait_ack("cropped-keyboard-drop", keyboard_root)
fs.write_text("phase", "cropped-keyboard-ready")
deadline = time.unscaled_elapsed() + 6
for not keyboard_dropped then
    await time.wait(0.01)
    assert(window.poll() and time.unscaled_elapsed() < deadline)
    ui.update(keyboard_root)
end
assert(not ui.dragging())
free(keyboard_root)

ui.set_viewport(640, 360, scale = window.scale.PIXEL_PERFECT, filter = window.filter.LINEAR)
assert(window.get_filter() == window.filter.NEAREST)
await wait_ack("linear", root)
window.set_viewport(640, 360, scale = window.scale.FIT)
ui.set_viewport(160, 90, scale = window.scale.PIXEL_PERFECT, filter = window.filter.NEAREST)
await wait_ack("reverse", marker)
window.resize(1000, 700)
await wait_size(vec2(1000, 700))
modes := [window.scale.FIT, window.scale.STRETCH, window.scale.PIXEL_PERFECT, window.scale.NONE, window.scale.FILL]
for index in count(modes) then
    ui.set_viewport(160, 90, scale = modes[index])
    await wait_ack("mode-{index}", marker)
end
free(modes)

ui.set_viewport(200, 140, scale = window.scale.STRETCH)
window.set_letterbox(#32253c)
art := canvas.create(8, 8)
draw.target(art)
draw.clear(#00ff00)
draw.target(nil)
art_view := ui.canvasview(art, size = vec2(8, 8))
free(art)
clip := ui.panel(art_view, size = vec2(6, 8), padding = 0)
ui.style(clip, clip = true)
bar_button := ui.button("")
ui.style(bar_button, size = vec2(24, 10))
bar := ui.hbox([clip, bar_button], spacing = 2)
ui.style(bar, offset = vec2(10, 2))
hud := ui.panel(bar, padding = 0)
letterbox_clicked := false
bar_button.pressed.connect(fn()
    assert(input.mouse_position() == window.to_logical(vec2(100, 30)))
    assert(input.mouse_position().y < 0, "HUD input can land outside the gameplay viewport")
    letterbox_clicked = true
end)
await wait_ack("letterbox", hud)
assert(ui.pick(hud, vec2(20, 6)) == bar_button, "The HUD button must cover the letterbox pointer sample")
fs.write_text("phase", "letterbox-input")
deadline = time.unscaled_elapsed() + 6
for not letterbox_clicked then
    await time.wait(0.01)
    assert(window.poll() and time.unscaled_elapsed() < deadline)
    ui.update(hud)
    if input.mouse_pressed("left") then fs.write_text("phase", "letterbox-pressed") end
end
await wait_ack("letterbox-clicked", hud)
free(hud)
window.set_letterbox(#000000)

if fs.exists("fullscreen.enabled") then
    assert(window.set_fullscreen(true))
    await wait_size(vec2(1600, 1000))
    ui.set_viewport(160, 90, scale = window.scale.NONE)
    await wait_ack("fullscreen", marker)
    assert(window.set_fullscreen(false))
    await wait_size(vec2(1000, 700))
end
ui.reset_viewport()
await wait_ack("reset", marker)
assert(ui.bounds(marker) == rect(0, 0, 640, 360))
free(marker)
free(root)
window.close()
print("independent UI presentation and input verified")
"""


def drive_viewport(directory, fullscreen):
    def drive(xdo, wait_for, env):
        def sample(stage, points):
            wait_for(stage)
            window = xdo("search", "--onlyvisible", "--name", "^Blit Independent UI$").splitlines()[0]
            fields = dict(line.split("=", 1) for line in xdo("getwindowgeometry", "--shell", window).splitlines())
            x, y, width, height = (int(fields[key]) for key in ("X", "Y", "WIDTH", "HEIGHT"))
            deadline = time.monotonic() + 4
            while time.monotonic() < deadline:
                frame = ImageGrab.grab(bbox=(x, y, x + width, y + height), xdisplay=env["DISPLAY"]).convert("RGB")
                observed = [(frame.getpixel(point), expected) for point, expected in points]
                if all(expected(actual) for actual, expected in observed):
                    (directory / f"{stage}.ack").touch()
                    return window
                time.sleep(0.02)
            raise AssertionError(f"{stage}: wrong drawable pixels {[pixel for pixel, _ in observed]}")

        def green(rgb):
            return rgb == (0, 255, 0)

        def blue(rgb):
            return rgb == (0, 0, 255)

        def alpha(rgb):
            return abs(rgb[0] - 128) <= 1 and rgb[1] == 0 and abs(rgb[2] - 127) <= 1

        def mixed(rgb):
            return rgb[1] > 20 and rgb[2] > 20

        window = sample("nearest", [((16, 16), green), ((17, 17), green), ((18, 16), alpha),
                                    ((45, 24), blue), ((46, 24), green), ((53, 24), green), ((54, 24), blue),
                                    ((80, 16), green), ((99, 35), green), ((100, 35), blue),
                                    ((16, 15), blue), ((800, 206), lambda p: p == (255, 160, 0)),
                                    ((920, 206), blue)])
        wait_for("input")
        xdo("windowfocus", "--sync", window)
        xdo("mousemove", "--window", window, 520, 100)
        xdo("click", 1)
        wait_for("clicked")
        xdo("mousemove", "--window", window, 516, 190)
        xdo("mousedown", 1)
        wait_for("drag-pressed")
        xdo("mousemove", "--window", window, 680, 190)
        wait_for("drag-active")
        xdo("mouseup", 1)
        wait_for("dropped")
        xdo("mousemove", "--window", window, 810, 220)
        xdo("click", 5)
        sample("empty-frame", [((16, 16), blue)])
        sample("cropped-choice", [((1162, 660), lambda p: p == (31, 195, 229)), ((1270, 708), blue)])
        wait_for("cropped-choice-input")
        xdo("mousemove", "--window", window, 1270, 660)
        xdo("mousedown", 1)
        wait_for("cropped-choice-pressed")
        xdo("mouseup", 1)
        sample("cropped-keyboard-drop", [((1254, 616), lambda p: p == (31, 195, 229))])
        wait_for("cropped-keyboard-ready")
        xdo("key", "Return")
        sample("linear", [((16, 15), mixed)])
        sample("reverse", [((418, 402), green), ((415, 402), blue)])
        for number, (x, y) in enumerate(((330, 388), (337, 402), (344, 390), (473, 357), (298, 402))):
            sample(f"mode-{number}", [((x, y), green)])
        window = sample("letterbox", [((79, 20), green), ((80, 20), lambda p: p == (50, 37, 60)),
                                        ((300, 85), blue)])
        wait_for("letterbox-input")
        xdo("mousemove", "--window", window, 100, 30)
        xdo("mousedown", 1)
        wait_for("letterbox-pressed")
        xdo("mouseup", 1)
        sample("letterbox-clicked", [((79, 20), green)])
        if fullscreen:
            sample("fullscreen", [((774, 507), green)])
        sample("reset", [((84, 150), green)])
    return drive


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="blit-ui-viewport-x11-") as temporary:
        directory = Path(temporary)
        wm = sys.argv[5:]
        if wm:
            (directory / "fullscreen.enabled").touch()
        exercise(*sys.argv[1:5], directory, source=PROGRAM, drive=drive_viewport(directory, bool(wm)),
                 success="independent UI presentation and input verified", screen="1600x1000x24", window_manager=wm)
