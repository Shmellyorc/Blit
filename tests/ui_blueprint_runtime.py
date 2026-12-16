import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from ui_blueprint_project import BLIT, ENV, PACKAGE, blueprint


FIXTURE, SOURCE = (Path(value).resolve() for value in sys.argv[2:4])


def command(program, cwd, *args):
    result = subprocess.run([str(program), *map(str, args)], cwd=cwd, env=ENV, capture_output=True,
                            text=True, encoding="utf-8", timeout=40)
    assert result.returncode == 0, (args, result.stderr)
    return result.stdout.strip()


def make_assets(project):
    assets = project / "assets"
    assets.mkdir(parents=True)
    command(FIXTURE, project, assets / "hud.ui")
    command(FIXTURE, project, assets / "invalid.ui", "--invalid")
    command(FIXTURE, project, assets / "row.ui", "--row")
    pixels = bytes((80, 160, 220)) * 64
    header = struct.pack("<2sIHHI", b"BM", 54 + len(pixels), 0, 0, 54)
    header += struct.pack("<IiiHHIIiiII", 40, 8, 8, 1, 24, 0, len(pixels), 0, 0, 0, 0)
    (assets / "atlas.bmp").write_bytes(header + pixels)
    (assets / "component.ui").write_bytes(blueprint())
    shutil.copyfile(SOURCE / "assets/fonts/DejaVuSans.ttf", assets / "face.ttf")


def main():
    with tempfile.TemporaryDirectory(prefix="blit blueprint runtime ") as temporary:
        project = Path(temporary)
        make_assets(project)
        if "--gpu" in sys.argv[4:]:
            shutil.copyfile(SOURCE / "tests/scripts/ui_blueprint_draw.bl", project / "draw.bl")
            assert command(BLIT, project, "draw.bl") == "blueprint patch and virtual row rendered"
            return
        shutil.copyfile(SOURCE / "tests/scripts/ui_blueprint_load.bl", project / "main.bl")
        expected = "blueprint instances and references verified"
        assert command(BLIT, project, "main.bl") == expected
        if PACKAGE:
            packaged = Path(command(BLIT, project, "build", "--backend", "vm", "main.bl").splitlines()[-1])
            assert not list(packaged.parent.rglob("*.bl"))
            assert command(packaged, packaged.parent) == expected

            expansion = project / "expansion"
            make_assets(expansion)
            (expansion / "xpack.json").write_text(json.dumps({
                "name": "Blueprint Fixture", "id": "org.blit.blueprint-fixture", "version": "1.0.0",
                "game": "org.blit.blueprint-test", "mount": "addons/blueprint",
            }), encoding="utf-8")
            archive = Path(command(BLIT, expansion, "build", "--xpack").splitlines()[-1])
            mounted = project / "mounted"
            mounted.mkdir()
            shutil.copyfile(archive, mounted / "blueprint.xpack")
            (mounted / "publish.json").write_text(json.dumps({
                "name": "Blueprint Test", "id": "org.blit.blueprint-test", "version": "1.0.0",
            }), encoding="utf-8")
            script = SOURCE.joinpath("tests/scripts/ui_blueprint_load.bl").read_text(encoding="utf-8")
            script = "import xpack\npack := xpack.mount(\"blueprint.xpack\")\n" + script.replace(
                '"assets/', '"addons/blueprint/assets/')
            (mounted / "main.bl").write_text(script + "\nxpack.unmount(pack)\n", encoding="utf-8")
            assert command(BLIT, mounted, "main.bl") == expected
            player = Path(command(BLIT, mounted, "build", "--backend", "vm", "main.bl").splitlines()[-1])
            shutil.copyfile(archive, player.parent / "blueprint.xpack")
            assert command(player, player.parent) == expected

        (project / "transient").mkdir()
        command(FIXTURE, project, project / "assets/dialog.ui", "--dialog")
        (project / "warm.bl").write_text("""import ui
import fs

picker := ui.blueprint("assets/dialog.ui")
first_picker := ui.instantiate(picker)
location := ui.file_dialog_location(first_picker)
free(first_picker)
fs.move("transient", "moved")
second_picker := ui.instantiate(picker)
free(picker)
assert(ui.file_dialog_location(second_picker) == location)
free(second_picker)

try
    root := ui.load("assets/invalid.ui")
    free(root)
    assert(false)
catch message
    assert(message == "ui.load: node 10 (HSLIDER): invalid UI value range, step or value")
end
fs.remove("assets/component.ui")
definition := ui.blueprint("assets/hud.ui")
fs.remove("assets/hud.ui")
fs.remove("assets/atlas.bmp")
fs.remove("assets/face.ttf")
first := ui.instantiate(definition)
second := ui.instantiate(definition)
free(definition)
assert(ui.text(first.refs.coins) == "source")
assert(ui.text(second.refs.coins) == "source")
ui.layout(second, size = vec2(100, 140))
free(first)
free(second)
print("blueprint resolved assets reused")
""", encoding="utf-8")
        assert command(BLIT, project, "warm.bl") == "blueprint resolved assets reused"


if __name__ == "__main__":
    main()
