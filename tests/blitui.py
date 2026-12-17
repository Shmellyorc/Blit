from pathlib import Path
import shutil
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


def run(program, cwd, *args):
    result = subprocess.run([str(program), *map(str, args)], cwd=cwd, env=ENV, capture_output=True,
                            text=True, encoding="utf-8", timeout=60)
    assert result.returncode == 0 and not result.stderr, (args, result.stdout, result.stderr)
    return result.stdout.strip()


def prepare(root):
    root.mkdir()
    (root / "prepare.test.bl").write_text(PREPARE, encoding="utf-8")
    run(BLIT, root, "prepare.test.bl")


def main():
    with tempfile.TemporaryDirectory(prefix="blitui test ") as directory:
        stage = Path(directory)
        app = stage / "designer"
        shutil.copytree(APP, app, ignore=shutil.ignore_patterns("build"))
        shutil.copyfile(SOURCE / "tests/scripts/blitui.bl", app / "driver.bl")
        run(BLIT, app, "--check", "main.bl")
        for mode in ("welcome", "folder", "manifest", "blueprint"):
            project = stage / mode
            prepare(project)
            assert run(BLIT, app, "driver.bl", "--", project, mode) == EXPECTED
        if PACKAGE:
            run(BLIT, app, "--check", "driver.bl")
            player = Path(run(BLIT, app, "build", "driver.bl", "--backend", "vm").splitlines()[-1])
            assert not list(player.parent.rglob("*.bl"))
            project = stage / "standalone"
            prepare(project)
            assert run(player, project, project, "blueprint") == EXPECTED


if __name__ == "__main__":
    main()
