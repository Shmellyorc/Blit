from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time

from ui_blueprint_project import BLIT, ENV, PACKAGE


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


def run(program, cwd, *args):
    result = subprocess.run([str(program), *map(str, args)], cwd=cwd, env=ENV, capture_output=True,
                            text=True, encoding="utf-8", timeout=60)
    assert result.returncode == 0 and not result.stderr, (args, result.stdout, result.stderr)
    return result.stdout.strip()


def prepare(root, mode):
    root.mkdir()
    (root / "prepare.test.bl").write_text(PREPARE, encoding="utf-8")
    run(BLIT, root, "prepare.test.bl")
    if mode in ("theme", "recovery"):
        shutil.copyfile(SOURCE / "assets/fonts/DejaVuSans.ttf", root / "display.ttf")
        (root / "prepare-theme.test.bl").write_text(PREPARE_THEME, encoding="utf-8")
        run(BLIT, root, "prepare-theme.test.bl")


def replay_atlas(app, project):
    shutil.copyfile(SOURCE / "tests/scripts/blitui-atlas.bl", app / "atlas-driver.bl")
    x, y, width, height = map(float, run(BLIT, app, "atlas-driver.bl", "--", project, "measure").split())
    frame = struct.Struct("<QHBBdddddd")

    def event(source_x, source_y, data=b""):
        return frame.pack(16666667, int(bool(data)), 1, 0,
                          x + width * source_x / 16, y + height * source_y / 12, 0, 0, 0, 0) + data

    press, release = b"\x03\x01", b"\x04\x01"
    trace = app / "atlas-replay.inp"
    trace.write_bytes(b"BLITINPT\x01\0\0\0"
                      + event(3.25, 2.25, press) + event(11.25, 8.25) + event(11.25, 8.25, release)
                      + event(5.1, 6.25, press) + event(7.25, 6.25) + event(7.25, 6.25, release))
    result = run(BLIT, app, "--replay-input", trace, "atlas-driver.bl", "--", project, "replay")
    assert result == "Atlas pointer replay verified"
    (app / "atlas-driver.bl").unlink()
    trace.unlink()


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


def main():
    with tempfile.TemporaryDirectory(prefix="blitui test ") as directory:
        stage = Path(directory)
        app = stage / "designer"
        shutil.copytree(APP, app, ignore=shutil.ignore_patterns("build"))
        shutil.copyfile(SOURCE / "tests/scripts/blitui.bl", app / "driver.bl")
        shutil.copyfile(SOURCE / "tests/scripts/blitui-recovery.bl", app / "recovery-driver.bl")
        run(BLIT, app, "--check", "main.bl")
        for mode in ("welcome", "folder", "manifest", "blueprint", "theme"):
            project = stage / mode
            prepare(project, mode)
            assert run(BLIT, app, "driver.bl", "--", project, mode) == EXPECTED
        replay_atlas(app, stage / "theme")
        replay_recovery(BLIT, app, stage / "recovery", "driver.bl", "--")
        if PACKAGE:
            run(BLIT, app, "--check", "driver.bl")
            player = Path(run(BLIT, app, "build", "driver.bl", "--backend", "vm").splitlines()[-1])
            assert not list(player.parent.rglob("*.bl"))
            for mode in ("blueprint", "theme"):
                project = stage / f"standalone-{mode}"
                prepare(project, mode)
                assert run(player, project, project, mode) == EXPECTED
            replay_recovery(player, app, stage / "standalone-recovery")


if __name__ == "__main__":
    main()
