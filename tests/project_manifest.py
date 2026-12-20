"""Exercise shared discovery, authoring ownership, and legacy migration."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


BLIT = Path(sys.argv[1]).resolve()


def run(cwd, *args, error=None, executable=BLIT):
    result = subprocess.run([executable, *args], cwd=cwd, capture_output=True, text=True, encoding="utf-8", timeout=30)
    if error:
        assert result.returncode and error in result.stderr, result
    else:
        assert not result.returncode and not result.stderr, result
    return result.stdout.strip()


def write(path, data):
    path.write_text(json.dumps(data, indent=2), encoding="utf-8")


with tempfile.TemporaryDirectory(prefix="blit-manifest-") as temp:
    outer = Path(temp)
    root = outer / "DigGame"
    nested = root / "assets/ui"
    (nested / "components").mkdir(parents=True)
    (root / "assets/graphics").mkdir()
    manifest = root / "blit.project"
    project = {"$schema": "https://example.invalid/blit.project.schema.json", "name": "DigGame",
               "id": "org.blit.diggame", "version": "2.1.0", "entry": "assets/ui/main.bl",
               "author": "Example", "description": "Manifest fixture", "output": "dist",
               "targets": {"demo": {"target": "linux-x64", "tags": ["demo", "demo"], "mode": "debug"}},
               "assets": {"include": ["assets/ui/screen.ui", "blit.project", "publish.json", "*.uiproject"],
                          "exclude": ["**/*.psd"]},
               "package": {"embedded": False, "compression": False},
               "windows": {"console": True}, "macos": {"category": "games"}}
    legacy = {"version": 1, "name": project["name"], "id": project["id"], "assets": ["assets"],
              "blueprints": ["assets/ui"], "components": ["assets/ui/components"], "themes": ["assets/ui"],
              "resources": {"image": "assets/graphics/ui.png"},
              "preview": {"width": 960, "height": 540, "scale": 1.25, "custom": True},
              "snap": {"enabled": True, "alignment": True, "grid": 8}, "editor": {"opaque": [1, 2]}}
    write(root / "publish.json", project)
    write(root / "screen.uiproject", dict(legacy, id="org.blit.conflict"))
    run(root, "init", error="use blit migrate")
    run(root, "migrate", error="conflicting project IDs")
    assert not manifest.exists()
    write(root / "screen.uiproject", legacy)
    legacy_bytes = [(root / name).read_bytes() for name in ("publish.json", "screen.uiproject")]
    assert "legacy files were kept" in run(outer, "migrate", root / "screen.uiproject")
    expected_ui = {key: value for key, value in legacy.items() if key not in ("name", "id", "version")}
    assert json.loads(manifest.read_text()) == dict(project, ui=expected_ui)
    run(root, "migrate", error="already exists")
    assert [(root / name).read_bytes() for name in ("publish.json", "screen.uiproject")] == legacy_bytes

    (root / "prepare.bl").write_text('''import image
import ui
tex := image.create(8, 8, #c6432b)
image.save(tex, "assets/graphics/ui.png")
free(tex)
skin := {rules := [{control := ui.control.PANEL, parts := [{part := ui.part.BACKGROUND,
    image := "assets/graphics/ui.png", region := rect(0, 0, 8, 8)}]}]}
ui.save_theme("assets/ui/skin.uitheme", skin)
free(skin)
component := {control := ui.control.IMAGE, properties := {image := "assets/graphics/ui.png"}}
ui.save_blueprint("assets/ui/components/icon.ui", component)
free(component)
hud := {control := ui.control.PANEL, properties := {theme := "assets/ui/skin.uitheme"},
    children := [{component := "assets/ui/components/icon.ui", refs := ["icon"]}]}
ui.save_blueprint("assets/ui/screen.ui", hud)
free(hud)
''', encoding="utf-8")
    (nested / "main.bl").write_text('''import fs
import ui
import system
hud := ui.load("assets/ui/screen.ui")
assert(hud.refs.icon != nil)
free(hud)
assert(fs.exists("assets/graphics/ui.png") and fs.exists("assets/ui/skin.uitheme"))
if system.has_feature("demo") then
    assert(not fs.exists("blit.project") and not fs.exists("publish.json") and not fs.exists("screen.uiproject"))
    print("packaged demo")
else print("source game") end
''', encoding="utf-8")
    run(root, "prepare.bl")
    assert run(nested, "main.bl") == "source game"

    probe = outer / "probe.bl"
    probe.write_text('''import system
import ui
args := system.arguments()
defer free(args)
project := ui.open_project(args[0])
assert(project.exists and project.canonical and project.settings.name == "DigGame")
assert(project.settings.id == "org.blit.diggame")
if count(args) > 1 then assert(project.selected == "assets/ui/screen.ui") end
assets := ui.project_assets(project)
assert(count(assets.assets) == 4 and count(assets.issues) == 0)
assert(assets.assets[1].kind == "component")
free(assets)
if project.settings.preview != nil then
    project.settings.preview.scale = 2
    ui.save_project(project.manifest, project.settings)
end
free(project)
''', encoding="utf-8")
    run(nested, probe, "--", ".")
    expected_ui["preview"]["scale"] = 2
    assert json.loads(manifest.read_text()) == dict(project, ui=expected_ui)
    malformed_ui = outer / "invalid-save.bl"
    malformed_ui.write_text('''import ui
current := ui.open_project()
defer free(current)
current.settings.preview.scale = 0
ui.save_project(current.manifest, current.settings)
''', encoding="utf-8")
    saved = manifest.read_bytes()
    run(root, malformed_ui, error="preview requires positive width, height and scale")
    assert manifest.read_bytes() == saved
    run(outer, "build", "--project", outer / "blit.project", error="cannot open project manifest")
    write(manifest, project)
    run(root, probe, "--", ".")
    run(outer, probe, "--", manifest)
    run(nested, probe, "--", "screen.ui", "selected")

    bad = nested / "blit.project"
    bad.write_text("{", encoding="utf-8")
    run(nested, probe, "--", ".", error="blit.project")
    run(nested, "build", error="blit.project")
    run(nested, "main.bl", error="blit.project")
    run(nested, "--check", "main.bl")
    bad.unlink()

    for target, memory, error in [
        ("linux-x64", "low", "publishing field 'targets.demo.memory' is only supported for browser targets"),
        ("web-wasm64", "extra", "publishing field 'targets.demo.memory' must be low, normal, high or maximum"),
        ("web-wasm32", 512, "publishing field 'memory' has the wrong JSON type"),
    ]:
        write(manifest, dict(project, targets={"demo": {"target": target, "memory": memory}}))
        run(root, "build", "--profile", "demo", error=error)
    write(manifest, project)

    if sys.platform == "linux" and os.uname().machine == "x86_64" and os.environ.get("BLIT_TEST_RUNTIME_DIR"):
        os.environ["BLIT_RUNTIME_DIR"] = os.environ["BLIT_TEST_RUNTIME_DIR"]
        game = Path(run(nested, "build", "--backend", "vm", "--profile", "demo").splitlines()[-1])
        explicit = run(outer, "build", "--project", manifest, "--backend", "vm", "--profile", "demo")
        assert game.parent == root / "dist" / "debug" / "linux-x64"
        assert Path(explicit.splitlines()[-1]) == game and game.is_file()
        away = outer / "standalone"
        game.parent.rename(away)
        root.rename(outer / "source-unavailable")
        assert run(away, executable=away / game.name) == "packaged demo"

    standalone = outer / "plain.bl"
    standalone.write_text('print("standalone")\n', encoding="utf-8")
    run(outer, "--check", standalone)
    assert run(outer, standalone) == "standalone"

print("Unified project discovery, legacy migration, UI ownership, and standalone compilation verified")
