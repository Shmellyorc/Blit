import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from ui_blueprint_runtime import BLIT, ENV, PACKAGE, SOURCE, blueprint, command, make_assets


def rejection(cwd, path, message):
    result = subprocess.run([str(BLIT), path], cwd=cwd, env=ENV, capture_output=True,
                            text=True, encoding="utf-8", timeout=30)
    assert result.returncode and message in result.stderr, result.stderr


def main():
    with tempfile.TemporaryDirectory(prefix="blit ui workspace ") as temporary:
        launcher = Path(temporary)
        workspace = launcher / "workspace"
        make_assets(workspace)
        for name in ("hud.ui", "invalid.ui", "row.ui", "component.ui"):
            (workspace / "assets" / name).unlink()
        (workspace / "assets/ui/components").mkdir(parents=True)
        (workspace / "assets/skins").mkdir()
        (workspace / "assets/skins/test.uitheme").write_text("{}", encoding="utf-8")
        (workspace / ".assets").mkdir()
        (workspace / ".assets/ignored.ui").write_bytes(b"invalid")
        shutil.copyfile(SOURCE / "tests/scripts/ui_workspace.bl", launcher / "workspace.bl")
        assert command(BLIT, launcher, "workspace.bl") == "UI workspace saved, discovered and rebuilt"
        assert not list(workspace.rglob(".blit-write-*"))
        manifest = workspace / "ui.uiproject"
        original = manifest.read_text(encoding="utf-8")
        assert "\n  \"version\": 1," in original
        assert json.loads(original)["components"] == ["assets/ui/components"]
        assert str(workspace) not in original

        moved = launcher / "Moved Workspace"
        workspace.rename(moved)
        manifest = moved / manifest.name
        (launcher / "check.bl").write_text("""import ui
project := ui.open_project("Moved Workspace/ui.uiproject")
catalog := ui.project_assets(project)
assert(count(catalog.issues) == 1)
assert(catalog.issues[0].related == "unavailable")
free(catalog)
free(project)
print("relocated UI project verified")
""", encoding="utf-8")
        assert command(BLIT, launcher, "check.bl") == "relocated UI project verified"
        (launcher / "current.bl").write_text("""import ui
project := ui.open_project()
assert(project.exists and project.settings.id == "blit.workspace.test")
free(project)
print("workspace working directory verified")
""", encoding="utf-8")
        assert command(BLIT, moved, launcher / "current.bl") == "workspace working directory verified"
        ui = moved / "assets/ui"
        (ui / "broken.ui").write_bytes(b"invalid")
        (launcher / "invalid.bl").write_text("""import ui
project := ui.open_project("Moved Workspace")
index := ui.project_assets(project)
assert(count(index.issues) == 2)
assert(index.issues[1].path == "assets/ui/broken.ui")
free(index)
ui.rebuild_project(project, "assets/ui/components/card.ui")
""", encoding="utf-8")
        rejection(launcher, "invalid.bl", "assets/ui/broken.ui")
        (ui / "broken.ui").unlink()

        (ui / "cycle.ui").write_bytes(blueprint("assets/ui/cycle.ui"))
        (launcher / "cycle.bl").write_text("""import ui
project := ui.open_project("Moved Workspace")
ui.rebuild_project(project, "assets/ui/components/card.ui")
""", encoding="utf-8")
        rejection(launcher, "cycle.bl", "assets/ui/cycle.ui -> assets/ui/cycle.ui")
        (ui / "cycle.ui").unlink()
        (launcher / "escape.bl").write_text("""import ui
ui.save_project("Moved Workspace/ui.uiproject", {version := 1, name := "Escape", assets := ["../escape"]})
""", encoding="utf-8")
        rejection(launcher, "escape.bl", "invalid project-relative asset location [assets -> ../escape]")
        assert manifest.read_text(encoding="utf-8") == original
        manifest.write_text('{"version": 1, "name": true}', encoding="utf-8")
        rejection(launcher, "check.bl", "a UI project requires a nonempty name")
        manifest.write_text('"unexpected manifest" trailing', encoding="utf-8")
        rejection(launcher, "check.bl", "unexpected data after JSON value [ui.uiproject byte")
        manifest.write_text(original, encoding="utf-8")
        (moved / "other.uiproject").write_text(original, encoding="utf-8")
        rejection(launcher, "cycle.bl", "multiple UI project manifests")
        (moved / "other.uiproject").unlink()

        (moved / "main.bl").write_text("""import ui
hud := ui.load("assets/ui/hud.ui")
assert(ui.text(hud.refs.left.refs.detail.refs.caption) == "New")
assert(ui.text(hud.refs.right.refs.detail.refs.caption) == "New")
free(hud)
print("rebuilt workspace runtime verified")
""", encoding="utf-8")
        expected = "rebuilt workspace runtime verified"
        assert command(BLIT, moved, "main.bl") == expected
        if PACKAGE:
            main = moved / "main.bl"
            code = main.read_text(encoding="utf-8")
            main.write_text(code.replace("import ui\n", 'import ui\nimport fs\nassert(not fs.exists("ui.uiproject"))\n'),
                            encoding="utf-8")
            publish = {"name": "Workspace Blueprint", "id": "blit.workspace-fixture", "version": "1.0.0",
                       "assets": {"include": ["assets/ui/hud.ui", "*.uiproject"]}}
            (moved / "publish.json").write_text(json.dumps(publish), encoding="utf-8")
            player = Path(command(BLIT, moved, "build", "--backend", "vm", "main.bl").splitlines()[-1])
            assert not list(player.parent.rglob("*.bl"))
            assert not list(player.parent.rglob("*.uiproject"))
            assert command(player, player.parent) == expected


if __name__ == "__main__":
    main()
