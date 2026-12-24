import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time

from ui_blueprint_project import BLIT, ENV, PACKAGE, designer_check


SOURCE = Path(sys.argv[2]).resolve()
APP = SOURCE / "tools/blitui"
EXPECTED = "Blit UI Designer session verified"
PREPARE = """import ui
settings := {version := 1, name := "Orbital Station", preview := {width := 320, height := 180, scale := 1}}
ui.save_project("station.uiproject", settings)
free(settings)
status := {control := ui.control.LABEL, properties := {text := "Docking systems ready", name := "readiness"}, refs := ["caption"]}
ui.save_blueprint("status.ui", status)
free(status)
layout := {control := ui.control.VBOX, properties := {padding := 22, spacing := 13, background := #1a2c44}, children := [
    {control := ui.control.LABEL, properties := {text := "Orbital station", name := "title", font_size := 28}},
    {component := "status.ui", refs := ["status"]},
    {control := ui.control.BUTTON, properties := {text := "Open hangar", name := "hangar"}}
]}
ui.save_blueprint("hangar.ui", layout)
free(layout)
"""
PREPARE_THEME = """import image
import ui
atlas := image.create(16, 12, #126ca1)
for y in 12 then
    for x in 8 then image.set_pixel(atlas, x, y, #c6432b) end
end
image.save(atlas, "tiles.png")
free(atlas)
example := {control := ui.control.NINEPATCH, properties := {
    patch := {image := "tiles.png", value := ninepatch(rect(0, 0, 16, 12), rect(1, 1, 1, 1))}
}}
ui.save_blueprint("skin.ui", example)
free(example)
"""
EXTERNAL_EDIT = """import ui
tree := ui.read_blueprint("hangar.ui")
tree.children[0].properties.text = "External arrival"
ui.save_blueprint("hangar.ui", tree)
free(tree)
"""
PACKAGED_GAME = """import fs
assert(fs.exists("skin.ui"))
assert(not fs.exists(".blitui/recovery") and not fs.exists("station.uiproject"))
print("Game assets verified")
"""
PATH_GAME = """import animation
import canvas
import draw
import fs
import image
import ui

assert(not fs.exists("graphics/ui.png"))
hud := ui.load("assets/ui/screen.ui")
target := canvas.create(160, 90)
draw.target(target)
draw.clear(#0e121a)
ui.draw(hud, size = vec2(160, 90))
draw.target(nil)
pixels := canvas.to_image(target)
assert(image.get_pixel(pixels, 5, 8) == #c6432b and image.get_pixel(pixels, 28, 8) == #126ca1)
assert(image.get_pixel(pixels, 50, 8) == #126ca1)
assert(image.get_pixel(pixels, 75, 8) == #c6432b)
assert(image.get_pixel(pixels, 100, 8) == #126ca1)
assert(image.get_pixel(pixels, 42, 38) == #126ca1)
assert(ui.text(hud.refs.caption) == "HUD")
assert(image.get_pixel(pixels, 70, 60) == #c6432b)
animation.set_frame(hud.nodes.badge.animator, 1)
free(pixels)
ui.focus(hud.refs.states)
draw.target(target)
ui.draw(hud, size = vec2(160, 90))
pixels = canvas.to_image(target)
assert(image.get_pixel(pixels, 75, 8) == #126ca1)
assert(image.get_pixel(pixels, 70, 60) == #126ca1)
free(pixels)
ui.style(hud.refs.states, enabled = false)
ui.draw(hud, size = vec2(160, 90))
draw.target(nil)
pixels = canvas.to_image(target)
assert(image.get_pixel(pixels, 75, 8) == #126ca1)
free(pixels)
free(target)
free(hud)
print("Game resources rendered")
"""
TEXTURE_GAME = """import canvas
import draw
import font
import fs
import image
import ui

assert(fs.exists("fonts/pixel.texturefont") and fs.exists("sheet.texturefont") and fs.exists("sheet.png"))
assert(fs.exists("fonts/ascii.texturefont") and fs.exists("ascii.png"))
assert(fs.exists("pixel.uitheme"))
face := font.load("fonts/pixel.texturefont")
assert(font.has_glyph(face, "0") and font.has_glyph(face, "/"))
free(face)
hud := ui.load("pixel.ui")
target := canvas.create(320, 180)
draw.target(target)
draw.clear(#0e121a)
ui.draw(hud, size = vec2(320, 180))
draw.target(nil)
assert(ui.text(ui.find(hud, "counter")) == "0/0")
assert(ui.bounds(ui.find(hud, "counter")).width >= 45)
pixels := canvas.to_image(target)
expected := image.load("designer-expected.png")
for y in 180 then
    for x in 320 then
        assert(image.get_pixel(pixels, x, y) == image.get_pixel(expected, x, y), "Pixel mismatch at {x}, {y}")
    end
end
free(expected)
free(pixels)
free(hud)

hud = ui.load("native-sizes.ui")
draw.target(target)
draw.clear(#0e121a)
ui.draw(hud, size = vec2(320, 180))
draw.target(nil)
face = font.load("fonts/native-size.texturefont")
bounds := ui.bounds(ui.find(hud, "native_direct"))
assert(vec2(bounds.width, bounds.height) == font.measure("AB\\nBA", face, size = 8))
free(face)
face = font.load("fonts/pixel.texturefont")
bounds = ui.bounds(ui.find(hud, "native_inherited"))
assert(vec2(bounds.width, bounds.height) == font.measure("0/0", face, size = 5))
free(face)
face = font.load("fonts/ascii.texturefont")
bounds = ui.bounds(ui.find(hud, "native_themed"))
assert(vec2(bounds.width, bounds.height) == font.measure("0/0", face, size = 1))
free(face)
pixels = canvas.to_image(target)
expected = image.load("native-size-expected.png")
for y in 180 then
    for x in 320 then
        assert(image.get_pixel(pixels, x, y) == image.get_pixel(expected, x, y), "Native size pixel mismatch at {x}, {y}")
    end
end
free(expected)
free(pixels)
free(target)
free(hud)
print("Texture font game pixels verified")
"""
PREPARE_VIEWPORT = """import ui

project := ui.open_project(".")
project.settings.preview.scale = 1.25
project.settings.snap = {enabled := true, grid := 8, alignment := true}
ui.save_project("station.uiproject", project.settings)
free(project)
tree := {control := ui.control.ANCHOR, properties := {padding := 12, anchor := vec2(0.25, 0.25)}, children := [
    {control := ui.control.PANEL, properties := {name := "Target", size := vec2(40, 32),
        margin := rect(2, 4, 6, 8), padding := 3, minimum := vec2(16, 12), maximum := vec2(120, 96),
        background := #376bab}},
    {control := ui.control.PANEL, properties := {name := "Sibling", size := vec2(56, 28), offset := vec2(116, 44),
        background := #33455d}}
]}
ui.save_blueprint("design.ui", tree)
free(tree)
"""
INPUT_MAGIC = b"BLITINPT\x01\0\0\0"
INPUT_FRAME = struct.Struct("<QHBBdddddd")


def run(program, cwd, *args):
    result = subprocess.run([str(program), *map(str, args)], cwd=cwd, env=ENV, capture_output=True,
                            text=True, encoding="utf-8", timeout=60)
    assert result.returncode == 0 and not result.stderr, (args, result.stdout, result.stderr)
    return result.stdout.strip()


def prepare(root, mode):
    root.mkdir()
    (root / "prepare.test.bl").write_text(PREPARE, encoding="utf-8")
    run(BLIT, root, "prepare.test.bl")
    if mode in ("theme", "recovery", "resource"):
        shutil.copyfile(SOURCE / "assets/fonts/DejaVuSans.ttf", root / "display.ttf")
        (root / "prepare-theme.test.bl").write_text(PREPARE_THEME, encoding="utf-8")
        run(BLIT, root, "prepare-theme.test.bl")
    if mode == "viewport":
        (root / "prepare-viewport.test.bl").write_text(PREPARE_VIEWPORT, encoding="utf-8")
        run(BLIT, root, "prepare-viewport.test.bl")


def verify_designer_assets(app):
    directory = app / "assets" / "designer"
    assets = {file: file.read_bytes() for file in directory.iterdir() if file.suffix in {".ui", ".uitheme"}}
    assert len(assets) == 3
    for file in assets:
        file.unlink()
    (directory / "chrome.png").unlink()
    run(BLIT, app, "--debug-memory", "author.bl")
    for file, original in assets.items():
        assert file.read_bytes() == original, file
        if file.suffix == ".ui":
            run(BLIT, app, *designer_check(file.relative_to(app)))


def mouse_frame(x, y, event=b"", wheel=0):
    return INPUT_FRAME.pack(16666667, int(bool(event)), 1, 0, x, y, 0, 0, 0, wheel) + event


def replay_fields(app):
    press, release = b"\x03\x01", b"\x04\x01"

    def text_event(value):
        encoded = value.encode("utf-8")
        return struct.pack("<BH", 5, len(encoded)) + encoded

    def key(event, scancode):
        return struct.pack("<BHHB", event, scancode, 0, 0)

    trace = app / "fields-replay.inp"
    trace.write_bytes(INPUT_MAGIC
                      + mouse_frame(20, 15, press) + mouse_frame(20, 15, release)
                      + mouse_frame(20, 15, text_event("Dock"))
                      + mouse_frame(120, 15, press) + mouse_frame(120, 15, release)
                      + mouse_frame(120, 15, text_event("!"))
                      + mouse_frame(20, 49, press) + mouse_frame(20, 49, release)
                      + mouse_frame(20, 49, text_event("57"))
                      + mouse_frame(20, 49, key(1, 41)) + mouse_frame(20, 49, key(2, 41))
                      + mouse_frame(20, 49, text_event("19")) + mouse_frame(20, 49, key(1, 40)))
    shutil.copyfile(SOURCE / "tests/scripts/blitui-fields.bl", app / "fields-driver.bl")
    assert run(BLIT, app, "--replay-input", trace, "fields-driver.bl") == "Fast editor fields verified"
    (app / "fields-driver.bl").unlink()
    trace.unlink()


def replay_persistence(app, project):
    (project / "assets/ui").mkdir(parents=True)
    manifest = project / "blit.project"
    original = '{"name":"Editor persistence","id":"org.blit.persistence"}\n'
    manifest.write_text(original, encoding="utf-8")
    driver = app / "persistence-driver.bl"
    shutil.copyfile(SOURCE / "tests/scripts/blitui-persistence.bl", driver)
    seed_root = project
    if os.name == "posix":
        seed_root = project.with_name("persistence-alias")
        seed_root.symlink_to(project.resolve(), target_is_directory=True)
    assert run(BLIT, app, driver.name, "--", seed_root, "seed") == "Two editor documents saved"
    second = project / "assets/ui/settings.ui"
    second_bytes = second.read_bytes()
    x, y = map(float, run(BLIT, app, driver.name, "--", project, "measure").split())

    def click(row):
        return mouse_frame(x, y + 26 * row, b"\x03\x01") + mouse_frame(x, y + 26 * row, b"\x04\x01")

    def enter(row):
        return (mouse_frame(x, y + 26 * row, struct.pack("<BHHB", 1, 40, 0, 0))
                + mouse_frame(x, y + 26 * row, struct.pack("<BHHB", 2, 40, 0, 0)))

    trace = project / "reopen.inp"
    # Focus loss clears the first click. The next pair can open the document.
    focus_lost = mouse_frame(x, y, b"\x06")
    trace.write_bytes(INPUT_MAGIC + mouse_frame(x, y) + click(0) + focus_lost + click(0) + click(0) + mouse_frame(x, y)
                      + click(1) + enter(1) + click(0) + enter(0))
    assert run(BLIT, app, "--virtual-time", "--replay-input", trace, driver.name, "--", project, "reopen") == (
        "Mouse and keyboard reopened both editor documents")
    prefs = json.loads((project / ".blitui/blit.project.canvas.json").read_text(encoding="utf-8"))
    assert prefs["assets/ui/hud.ui"]["view"]["grid"] == 12
    assert prefs["assets/ui/settings.ui"]["view"]["zoom"] == 0.85
    assert second.read_bytes() == second_bytes and manifest.read_text(encoding="utf-8") == original
    driver.unlink()


def replay_atlas(app, project):
    shutil.copyfile(SOURCE / "tests/scripts/blitui-atlas.bl", app / "atlas-driver.bl")
    x, y, width, height = map(float, run(BLIT, app, "atlas-driver.bl", "--", project, "measure").split())
    def event(source_x, source_y, data=b""):
        return mouse_frame(x + width * source_x / 16, y + height * source_y / 12, data)

    press, release = b"\x03\x01", b"\x04\x01"
    trace = app / "atlas-replay.inp"
    trace.write_bytes(INPUT_MAGIC
                      + event(3.25, 2.25, press) + event(11.25, 8.25) + event(11.25, 8.25, release)
                      + event(5.1, 6.25, press) + event(7.25, 6.25) + event(7.25, 6.25, release))
    result = run(BLIT, app, "--replay-input", trace, "atlas-driver.bl", "--", project, "replay")
    assert result == "Atlas pointer replay verified"
    (app / "atlas-driver.bl").unlink()
    trace.unlink()


def replay_viewport(app, root, packaged=None):
    prepare(root, "viewport")
    if packaged is None:
        measured = run(BLIT, app, "driver.bl", "--", root, "viewport_measure")
    else:
        measured = run(packaged, root, root, "viewport_measure")
    # Measuring exercises and saves the view. Replay starts from the defaults.
    (root / ".blitui/station.uiproject.canvas.json").unlink(missing_ok=True)
    (x, y, width, height, sample_x, sample_y, row_x, row_y, row_handle_x, row_handle_y,
     row_finish_x, row_finish_y) = map(float, measured.split())
    target_x, target_y = x + width * 96 / 320, y + height * 60 / 180
    pick_x, pick_y = target_x + 30, target_y + 12
    scale_x, scale_y = width / 320 * 1.15, height / 180 * 1.15
    end_x = pick_x + 20 * scale_x
    end_y = pick_y + 16 * scale_y
    move_x = pick_x + 6 * scale_x
    move_y = pick_y + 4 * scale_y
    moved_x = move_x + 11 * scale_x
    moved_y = move_y + 15 * scale_y
    shift_down = struct.pack("<BHHB", 1, 225, 1, 0)
    shift_up = struct.pack("<BHHB", 2, 225, 0, 0)
    escape_down = struct.pack("<BHHB", 1, 41, 0, 0)
    escape_up = struct.pack("<BHHB", 2, 41, 0, 0)
    sibling_x, sibling_y = x + width * 216 / 320, y + height * 102 / 180
    trace = root / "viewport-replay.inp"
    trace.write_bytes(INPUT_MAGIC
                      + mouse_frame(target_x, target_y, wheel=1)
                      + mouse_frame(target_x, target_y, wheel=1)
                      + mouse_frame(target_x, target_y, b"\x03\x02")
                      + mouse_frame(pick_x, pick_y)
                      + mouse_frame(pick_x, pick_y, b"\x04\x02")
                      + mouse_frame(pick_x, pick_y, b"\x03\x01")
                      + mouse_frame(pick_x, pick_y, b"\x04\x01")
                      + mouse_frame(end_x, end_y, b"\x03\x01")
                      + mouse_frame(end_x + 12 * scale_x, end_y + 8 * scale_y)
                      + mouse_frame(end_x + 12 * scale_x, end_y + 8 * scale_y, escape_down)
                      + mouse_frame(end_x + 12 * scale_x, end_y + 8 * scale_y, b"\x04\x01")
                      + mouse_frame(end_x, end_y, escape_up)
                      + mouse_frame(end_x, end_y, b"\x03\x01")
                      + mouse_frame(end_x + 20 * scale_x, end_y + 12 * scale_y)
                      + mouse_frame(end_x + 20 * scale_x, end_y + 12 * scale_y, b"\x04\x01")
                      + mouse_frame(move_x, move_y, b"\x03\x01")
                      + mouse_frame(moved_x, moved_y)
                      + mouse_frame(moved_x, moved_y, escape_down)
                      + mouse_frame(moved_x, moved_y, b"\x04\x01")
                      + mouse_frame(move_x, move_y, escape_up)
                      + mouse_frame(move_x, move_y, b"\x03\x01")
                      + mouse_frame(moved_x, moved_y)
                      + mouse_frame(move_x, move_y, b"\x04\x01")
                      + mouse_frame(move_x, move_y, b"\x03\x01")
                      + mouse_frame(moved_x, moved_y)
                      + mouse_frame(moved_x, moved_y, b"\x04\x01")
                      + mouse_frame(sibling_x, sibling_y, shift_down)
                      + mouse_frame(sibling_x, sibling_y, b"\x03\x01")
                      + mouse_frame(sibling_x, sibling_y, b"\x04\x01")
                      + mouse_frame(sibling_x, sibling_y, shift_up)
                      + mouse_frame(sibling_x, sibling_y, b"\x03\x01")
                      + mouse_frame(sibling_x + 18, sibling_y - 9)
                      + mouse_frame(sibling_x + 18, sibling_y - 9, b"\x04\x01")
                      + mouse_frame(sample_x, sample_y, b"\x03\x01")
                      + mouse_frame(sample_x, sample_y, b"\x04\x01")
                      + mouse_frame(row_x, row_y, b"\x03\x01")
                      + mouse_frame(row_x, row_y, b"\x04\x01")
                      + mouse_frame(row_handle_x, row_handle_y, b"\x03\x01")
                      + mouse_frame(row_finish_x, row_finish_y)
                      + mouse_frame(row_finish_x, row_finish_y, b"\x04\x01"))
    if packaged is None:
        result = run(BLIT, app, "--replay-input", trace, "driver.bl", "--", root, "viewport_replay")
    else:
        result = run(packaged, root, "--blit-replay-input", trace, root, "viewport_replay")
    assert result == EXPECTED


def replay_resource(app, root, packaged=None):
    prepare(root, "resource")
    if packaged is None:
        measured = run(BLIT, app, "driver.bl", "--", root, "resource_measure")
    else:
        measured = run(packaged, root, root, "resource_measure")
    x, y, hierarchy_x, hierarchy_y, target_x, target_y = map(float, measured.split())
    trace = root / "resource-replay.inp"
    trace.write_bytes(INPUT_MAGIC + mouse_frame(x, y) + mouse_frame(x, y, b"\x03\x01")
                      + mouse_frame(hierarchy_x, hierarchy_y)
                      + mouse_frame(target_x, target_y) + mouse_frame(target_x, target_y, b"\x04\x01"))
    if packaged is None:
        result = run(BLIT, app, "--replay-input", trace, "driver.bl", "--", root, "resource_replay")
    else:
        result = run(packaged, root, "--blit-replay-input", trace, root, "resource_replay")
    assert result == EXPECTED


def replay_recovery(program, app, root, *entry):
    prepare(root, "recovery")
    originals = {name: (root / name).read_bytes() for name in ("hangar.ui", "skin.ui")}
    arguments = [str(program), *entry, str(root), "crash"]
    with subprocess.Popen(arguments, cwd=app, env=ENV, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
        try:
            deadline = time.monotonic() + 20
            ready = root / "editor-ready"
            while not ready.exists() and process.poll() is None and time.monotonic() < deadline:
                time.sleep(0.05)
            interrupted = ready.exists() and process.poll() is None
        finally:
            if process.poll() is None:
                process.kill()
            stdout, stderr = process.communicate(timeout=5)
    assert interrupted and not stderr, (arguments, stdout, stderr)
    assert len(list((root / ".blitui/recovery").glob("*.blrecover"))) == 3
    assert all((root / name).read_bytes() == before for name, before in originals.items())
    if PACKAGE and program != BLIT:
        (root / "game.bl").write_text(PACKAGED_GAME, encoding="utf-8")
        game = Path(run(BLIT, root, "build", "game.bl", "--backend", "vm").splitlines()[-1])
        assert run(game, game.parent) == "Game assets verified"
    (root / "external-edit.test.bl").write_text(EXTERNAL_EDIT, encoding="utf-8")
    run(BLIT, root, "external-edit.test.bl")
    (root / ".blitui/recovery/broken.blrecover").write_bytes(b"truncated")
    assert run(program, app, *entry, root, "recover") == EXPECTED
    assert not list((root / ".blitui/recovery").glob("*.blrecover"))
    assert run(program, app, *entry, root, "keep") == EXPECTED
    assert len(list((root / ".blitui/recovery").glob("*.blrecover"))) == 1
    assert run(program, app, *entry, root, "discard") == EXPECTED
    assert not list((root / ".blitui/recovery").glob("*.blrecover"))


def verify_game_paths(app, stage):
    root = stage / "DigGame"
    root.mkdir()
    shutil.copyfile(SOURCE / "assets/fonts/DejaVuSans.ttf", stage / "face.ttf")
    (root / "main.bl").write_text(PATH_GAME, encoding="utf-8")
    (root / "publish.json").write_text('''{
        "name": "Path regression", "id": "org.blit.path-regression", "version": "1.0.0",
        "entry": "main.bl", "assets": {"include": ["assets/ui/screen.ui"]}
    }''', encoding="utf-8")
    assert run(BLIT, app, "driver.bl", "--", root, "game_paths") == EXPECTED
    # Deliberately start outside the game directory; ordinary loading uses the entry's root.
    assert run(BLIT, stage, root / "main.bl") == "Game resources rendered"
    if PACKAGE:
        game = Path(run(BLIT, root, "build", "--backend", "vm").splitlines()[-1])
        bundle = stage / "displaced-game"
        shutil.copytree(game.parent, bundle)
        shutil.rmtree(root)
        assert run(bundle / game.name, stage) == "Game resources rendered"


def verify_texture_game(root, stage):
    (root / "main.bl").write_text(TEXTURE_GAME, encoding="utf-8")
    manifest = {
        "name": "Texture font regression", "id": "org.blit.texture-regression", "version": "1.0.0",
        "entry": "main.bl", "assets": {"include": ["pixel.ui", "designer-expected.png", "native-sizes.ui", "native-size-expected.png"]}
    }
    (root / "publish.json").write_text(json.dumps(manifest), encoding="utf-8")
    assert run(BLIT, stage, root / "main.bl") == "Texture font game pixels verified"
    if PACKAGE:
        manifest["assets"]["exclude"] = ["sheet.png"]
        (root / "publish.json").write_text(json.dumps(manifest), encoding="utf-8")
        rejected = subprocess.run([str(BLIT), "build", "--backend", "vm"], cwd=root, env=ENV,
                                  capture_output=True, text=True, timeout=60)
        assert rejected.returncode != 0 and "required texture font source is missing or excluded" in rejected.stderr, rejected.stderr
        del manifest["assets"]["exclude"]
        (root / "publish.json").write_text(json.dumps(manifest), encoding="utf-8")
        game = Path(run(BLIT, root, "build", "--backend", "vm").splitlines()[-1])
        bundle = stage / "texture-game-bundle"
        shutil.copytree(game.parent, bundle)
        assert not list(bundle.rglob("*.bl"))
        root.rename(stage / "texture-game-source")
        assert run(bundle / game.name, stage) == "Texture font game pixels verified"


def replay_toolbar(app, root, packaged=None):
    prepare(root, "toolbar")
    if packaged is None:
        measured = run(BLIT, app, "driver.bl", "--", root, "toolbar_measure")
    else:
        measured = run(packaged, root, root, "toolbar_measure")
    x, y = map(float, measured.split())
    trace = root / "toolbar-replay.inp"
    trace.write_bytes(INPUT_MAGIC + mouse_frame(x, y, b"\x03\x01") + mouse_frame(x, y, b"\x04\x01")
                      + mouse_frame(2, 2) + mouse_frame(x, y)
                      + mouse_frame(x, y, b"\x03\x01") + mouse_frame(x, y, b"\x04\x01"))
    if packaged is None:
        result = run(BLIT, app, "--replay-input", trace, "driver.bl", "--", root, "toolbar_replay")
    else:
        result = run(packaged, root, "--blit-replay-input", trace, root, "toolbar_replay")
    assert result == EXPECTED


def replay_hierarchy_selection(app, root, packaged=None):
    prepare(root, "hierarchy_selection")
    if packaged is None:
        measured = run(BLIT, app, "driver.bl", "--", root, "hierarchy_selection_measure")
    else:
        measured = run(packaged, root, root, "hierarchy_selection_measure")
    x, y = map(float, measured.split())

    def click(row):
        return mouse_frame(x, y + row * 25, b"\x03\x01") + mouse_frame(x, y + row * 25, b"\x04\x01")

    def key(event, code, modifiers=0):
        return mouse_frame(x, y, struct.pack("<BHHB", event, code, modifiers, 0))

    trace = root / "hierarchy-selection.inp"
    trace.write_bytes(INPUT_MAGIC + click(0) + click(2) + click(3)
                      + key(1, 224, 0x0040) + click(4)
                      + key(2, 224) + key(1, 225, 0x0001) + click(2)
                      + click(3) + key(2, 225) + click(2) + click(0))
    if packaged is None:
        result = run(BLIT, app, "--replay-input", trace, "driver.bl", "--", root, "hierarchy_selection_replay")
    else:
        result = run(packaged, root, "--blit-replay-input", trace, root, "hierarchy_selection_replay")
    assert result == EXPECTED


def replay_label(app, root, packaged=None):
    trace = root / "label-replay.inp"
    content = b"0/0"
    trace.write_bytes(INPUT_MAGIC + mouse_frame(0, 0, struct.pack("<BH", 5, len(content)) + content))
    if packaged is None:
        result = run(BLIT, app, "--replay-input", trace, "driver.bl", "--", root, "label_replay")
    else:
        result = run(packaged, root, "--blit-replay-input", trace, root, "label_replay")
    assert result == EXPECTED


def replay_array_drag(app, root, packaged=None):
    prepare(root, "array_drag")
    if packaged is None:
        measured = run(BLIT, app, "driver.bl", "--", root, "array_drag_measure")
    else:
        measured = run(packaged, root, root, "array_drag_measure")
    sx, sy, tx, ty = map(float, measured.split())
    trace = root / "array-drag.inp"
    trace.write_bytes(INPUT_MAGIC + mouse_frame(sx, sy) + mouse_frame(sx, sy, b"\x03\x01")
                      + mouse_frame(tx, ty) + mouse_frame(tx, ty) + mouse_frame(tx, ty, b"\x04\x01"))
    if packaged is None:
        result = run(BLIT, app, "--replay-input", trace, "driver.bl", "--", root, "array_drag_replay")
    else:
        result = run(packaged, root, "--blit-replay-input", trace, root, "array_drag_replay")
    assert result == EXPECTED


def replay_animation_editor(app, root, packaged=None):
    prepare(root, "animation_editor")

    def execute(mode, trace=None):
        if packaged is None:
            prefix = ("--replay-input", trace) if trace is not None else ()
            return run(BLIT, app, *prefix, "driver.bl", "--", root, mode)
        prefix = ("--blit-replay-input", trace) if trace is not None else ()
        return run(packaged, root, *prefix, root, mode)

    x, y, cell, fx, fy, f2x, f2y, tx, ty = map(float, execute("animation_editor_measure").split())

    def click(px, py):
        return mouse_frame(px, py, b"\x03\x01") + mouse_frame(px, py, b"\x04\x01")

    def key(px, py, event, code, modifiers=0):
        return mouse_frame(px, py, struct.pack("<BHHB", event, code, modifiers, 0))

    trace = root / "animation-editor.inp"
    trace.write_bytes(INPUT_MAGIC
                      + click(x, y)
                      + key(x, y, 1, 224, 0x0040) + click(x + cell * 2, y)
                      + key(x, y, 1, 225, 0x0041) + click(x, y + cell)
                      + key(x, y, 2, 225, 0x0040) + key(x, y, 2, 224)
                      + click(fx, fy)
                      + key(fx, fy, 1, 224, 0x0040) + click(f2x, f2y) + key(fx, fy, 2, 224)
                      + mouse_frame(fx, fy) + mouse_frame(fx, fy, b"\x03\x01")
                      + mouse_frame(tx, ty) + mouse_frame(tx, ty) + mouse_frame(tx, ty, b"\x04\x01")
                      + key(tx, ty, 1, 224, 0x0040) + key(tx, ty, 1, 7, 0x0040)
                      + key(tx, ty, 2, 7, 0x0040) + key(tx, ty, 2, 224)
                      + key(tx, ty, 1, 76) + key(tx, ty, 2, 76)
                      + mouse_frame(fx, fy, b"\x03\x03") + mouse_frame(fx, fy, b"\x04\x03"))
    assert execute("animation_editor_replay", trace) == EXPECTED


def replay_color_picker(app, root, packaged=None):
    prepare(root, "color_picker")

    def execute(mode, trace=None):
        if packaged is None:
            prefix = ("--replay-input", trace) if trace is not None else ()
            return run(BLIT, app, *prefix, "driver.bl", "--", root, mode)
        prefix = ("--blit-replay-input", trace) if trace is not None else ()
        return run(packaged, root, *prefix, root, mode)

    bx, by, x, y, width = map(float, execute("color_picker_measure").split())
    inner_width, row = width - 12, (220 - 12) / 7

    def click(px, py):
        return mouse_frame(px, py, b"\x03\x01") + mouse_frame(px, py, b"\x04\x01")

    def tab(index):
        return click(x + 6 + (index + 0.5) * inner_width / 4, y + 6 + row / 2)

    def field(index, value):
        px, py = x + width - 36, y + 6 + (index + 2.5) * row
        encoded = value.encode("utf-8")
        return (click(px, py) + mouse_frame(px, py, struct.pack("<BH", 5, len(encoded)) + encoded)
                + mouse_frame(px, py, struct.pack("<BHHB", 1, 40, 0, 0))
                + mouse_frame(px, py, struct.pack("<BHHB", 2, 40, 0, 0)))

    trace = root / "color-picker.inp"
    trace.write_bytes(INPUT_MAGIC + click(bx, by) + tab(1) + tab(2) + tab(3) + tab(0)
                      + tab(1) + field(3, "0.25") + tab(2) + tab(3) + field(4, "#ABCDEF33")
                      + tab(0) + tab(3))
    assert execute("color_picker_replay", trace) == EXPECTED
    assert execute("color_picker_reopen") == EXPECTED


def main():
    with tempfile.TemporaryDirectory(prefix="blitui test ") as directory:
        stage = Path(directory)
        app = stage / "designer"
        shutil.copytree(APP, app, ignore=shutil.ignore_patterns("build"))
        shutil.copyfile(SOURCE / "tests/scripts/blitui.bl", app / "driver.bl")
        shutil.copyfile(SOURCE / "tests/scripts/blitui-recovery.bl", app / "recovery-driver.bl")
        shutil.copyfile(SOURCE / "tests/scripts/blitui-viewport.bl", app / "viewport-driver.bl")
        print("Verifying designer assets, fields and document persistence", flush=True)
        run(BLIT, app, "--check", "main.bl")
        verify_designer_assets(app)
        replay_fields(app)
        replay_persistence(app, stage / "persistence")
        for mode in ("welcome", "folder", "manifest", "blueprint", "theme", "workspace", "texture_font", "inspector_metadata"):
            project = stage / mode
            prepare(project, mode)
            assert run(BLIT, app, "driver.bl", "--", project, mode) == EXPECTED
        replay_toolbar(app, stage / "toolbar")
        replay_hierarchy_selection(app, stage / "hierarchy-selection")
        replay_array_drag(app, stage / "array-drag")
        replay_animation_editor(app, stage / "animation-editor")
        replay_color_picker(app, stage / "color-picker")
        replay_label(app, stage / "texture_font")
        verify_texture_game(stage / "texture_font", stage)
        print("Replaying atlas, viewport, resources and recovery from source", flush=True)
        replay_atlas(app, stage / "theme")
        replay_viewport(app, stage / "viewport")
        replay_resource(app, stage / "resource")
        verify_game_paths(app, stage)
        replay_recovery(BLIT, app, stage / "recovery", "driver.bl", "--")
        if PACKAGE:
            print("Publishing and replaying the standalone designer", flush=True)
            run(BLIT, app, "--check", "driver.bl")
            player = Path(run(BLIT, app, "build", "driver.bl", "--backend", "vm").splitlines()[-1])
            assert not list(player.parent.rglob("*.bl"))
            for mode in ("welcome", "blueprint", "theme", "workspace", "texture_font", "inspector_metadata"):
                project = stage / f"standalone-{mode}"
                prepare(project, mode)
                assert run(player, project, project, mode) == EXPECTED
            replay_toolbar(app, stage / "standalone-toolbar", packaged=player)
            replay_hierarchy_selection(app, stage / "standalone-hierarchy-selection", packaged=player)
            replay_array_drag(app, stage / "standalone-array-drag", packaged=player)
            replay_animation_editor(app, stage / "standalone-animation-editor", packaged=player)
            replay_color_picker(app, stage / "standalone-color-picker", packaged=player)
            replay_label(app, stage / "standalone-texture_font", packaged=player)
            replay_recovery(player, app, stage / "standalone-recovery")
            replay_viewport(app, stage / "standalone-viewport", packaged=player)
            replay_resource(app, stage / "standalone-resource", packaged=player)


if __name__ == "__main__":
    main()
