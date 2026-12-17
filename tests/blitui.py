from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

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


def run(program, cwd, *args):
    result = subprocess.run([str(program), *map(str, args)], cwd=cwd, env=ENV, capture_output=True,
                            text=True, encoding="utf-8", timeout=60)
    assert result.returncode == 0 and not result.stderr, (args, result.stdout, result.stderr)
    return result.stdout.strip()


def prepare(root, mode):
    root.mkdir()
    (root / "prepare.test.bl").write_text(PREPARE, encoding="utf-8")
    run(BLIT, root, "prepare.test.bl")
    if mode == "theme":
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


def main():
    with tempfile.TemporaryDirectory(prefix="blitui test ") as directory:
        stage = Path(directory)
        app = stage / "designer"
        shutil.copytree(APP, app, ignore=shutil.ignore_patterns("build"))
        shutil.copyfile(SOURCE / "tests/scripts/blitui.bl", app / "driver.bl")
        run(BLIT, app, "--check", "main.bl")
        for mode in ("welcome", "folder", "manifest", "blueprint", "theme"):
            project = stage / mode
            prepare(project, mode)
            assert run(BLIT, app, "driver.bl", "--", project, mode) == EXPECTED
        replay_atlas(app, stage / "theme")
        if PACKAGE:
            run(BLIT, app, "--check", "driver.bl")
            player = Path(run(BLIT, app, "build", "driver.bl", "--backend", "vm").splitlines()[-1])
            assert not list(player.parent.rglob("*.bl"))
            for mode in ("blueprint", "theme"):
                project = stage / f"standalone-{mode}"
                prepare(project, mode)
                assert run(player, project, project, mode) == EXPECTED


if __name__ == "__main__":
    main()
