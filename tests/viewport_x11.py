from pathlib import Path
import sys
import tempfile
import time

from PIL import ImageGrab

from input_x11 import exercise


PROGRAM = """import canvas
import draw
import fs
import time
import window

fn sample(stage : string, source : canvas)
    draw.clear(#ff0000)
    draw.blit(source, vec2(0, 0))
    window.present()
    fs.write_text("phase", stage)
    acknowledgment := "{stage}.ack"
    for not fs.exists(acknowledgment) then
        await time.wait(0.01)
        assert(window.poll())
    end
end

assert(window.get_scale() == nil and window.viewport_scale() == nil)
assert(window.get_vsync() == nil and window.get_fps_cap() == nil)
window.create(96, 64, "Blit filter sample", 2, 2, window.scale.FIT, filter = window.filter.NEAREST)
assert(window.get_scale() == window.scale.FIT and window.viewport_scale() == vec2(32, 32))
assert(window.get_vsync() and window.get_fps_cap() == 0)
changed_vsync := window.set_vsync(false)
assert(window.get_vsync() == not changed_vsync)
assert(window.set_vsync(true) and window.get_vsync())
window.set_fps_cap(59.94)
assert(window.get_fps_cap() == 59.94)
window.set_fps_cap(0)
assert(window.set_position(vec2(-12, 24)))
assert(window.set_position(vec2(24, 24)))
window.set_letterbox(#00ff00)
assert(window.get_filter() == window.filter.NEAREST)
assert(window.viewport() == rect(16, 0, 64, 64))
// Primitives already rasterize at drawable density. Use a fixed source to exercise sampling.
source := canvas.create(2, 2, canvas.resolution.FIXED)
draw.target(source)
draw.clear(#ff0000)
draw.rect(rect(1, 0, 1, 2), #0000ff)
draw.target(nil)
await sample("fit-nearest", source)

assert(window.set_filter(window.filter.LINEAR))
assert(window.viewport() == rect(16, 0, 64, 64))
await sample("fit-linear", source)

window.set_viewport(2, 2, window.scale.STRETCH)
assert(window.get_scale() == window.scale.STRETCH and window.viewport_scale() == vec2(48, 32))
assert(window.get_filter() == window.filter.LINEAR)
assert(window.viewport() == rect(0, 0, 96, 64))
assert(window.to_logical(vec2(48, 32)) == vec2(1, 1))
await sample("stretch-linear", source)

assert(window.set_filter(window.filter.NEAREST))
await sample("stretch-nearest", source)

window.set_viewport(2, 2, window.scale.PIXEL_PERFECT, filter = window.filter.NEAREST)
assert(window.get_filter() == window.filter.NEAREST)
assert(window.to_logical(vec2(48, 32)) == vec2(1, 1))
await sample("pixel-perfect-nearest", source)
free(source)
window.close()
assert(window.get_scale() == nil and window.get_vsync() == nil and window.get_fps_cap() == nil)
print("viewport filters verified")
"""


def solid(pixel, channel):
    return pixel[channel] >= 250 and all(value <= 5 for index, value in enumerate(pixel) if index != channel)


def mixed(pixel):
    red, green, blue = pixel
    return 30 < red < 225 and green <= 5 and 30 < blue < 225


def sample_frame(display, bounds, stage, linear, margin_channel):
    deadline = time.monotonic() + 4
    while time.monotonic() < deadline:
        frame = ImageGrab.grab(bbox=bounds, xdisplay=display).convert("RGB")
        margin, left, right = (frame.getpixel((x, 32)) for x in (4, 46, 49))
        edge = (mixed(left) and mixed(right)) if linear else (solid(left, 0) and solid(right, 2))
        if solid(margin, margin_channel) and edge:
            return
        time.sleep(0.02)
    raise AssertionError(f"{stage} did not render the expected pixels. Margin {margin}, edge {left}, {right}")


def drive_filter(directory):
    def drive(xdo, wait_for, driver):
        for stage, linear, stretch in (
            ("fit-nearest", False, False),
            ("fit-linear", True, False),
            ("stretch-linear", True, True),
            ("stretch-nearest", False, True),
            ("pixel-perfect-nearest", False, False),
        ):
            wait_for(stage)
            window = xdo("search", "--onlyvisible", "--name", "^Blit filter sample$").splitlines()[0]
            geometry = dict(line.split("=", 1) for line in xdo("getwindowgeometry", "--shell", window).splitlines())
            x, y, width, height = (int(geometry[key]) for key in ("X", "Y", "WIDTH", "HEIGHT"))
            assert (width, height) == (96, 64), geometry
            sample_frame(driver["DISPLAY"], (x, y, x + width, y + height), stage, linear, 0 if stretch else 1)
            (directory / f"{stage}.ack").touch()
    return drive


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="blit-viewport-x11-") as temporary:
        directory = Path(temporary)
        exercise(*sys.argv[1:], directory, source=PROGRAM, drive=drive_filter(directory),
                 success="viewport filters verified")
