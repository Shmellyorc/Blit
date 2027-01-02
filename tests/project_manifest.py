"""Exercise project discovery, asset dependencies, and legacy migration."""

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
    nested = root / "assets/fonts"
    nested.mkdir(parents=True)
    (root / "assets/graphics").mkdir()
    manifest = root / "blit.project"
    project = {"$schema": "https://example.invalid/blit.project.schema.json", "name": "DigGame",
               "id": "org.blit.diggame", "version": "2.1.0", "entry": "assets/fonts/main.bl",
               "author": "Example", "description": "Manifest fixture", "output": "dist",
               "targets": {"demo": {"target": "linux-x64", "tags": ["demo", "demo"], "mode": "debug"}},
               "assets": {"include": ["assets/fonts/glyphs.texturefont", "blit.project", "publish.json"],
                          "exclude": ["**/*.psd"]},
               "package": {"embedded": False, "compression": False},
               "windows": {"console": True}, "macos": {"category": "games"}}
    legacy = root / "publish.json"
    write(legacy, project)
    run(root, "init", error="use blit migrate")
    legacy_bytes = legacy.read_bytes()
    assert "legacy files were kept" in run(outer, "migrate", root)
    assert json.loads(manifest.read_text()) == project
    run(root, "migrate", error="already exists")
    assert legacy.read_bytes() == legacy_bytes

    (root / "prepare.bl").write_text('''import image
tex := image.create(8, 8, #ff00ff)
image.set_pixel(tex, 2, 2, #c6432b)
image.set_pixel(tex, 3, 2, #c6432b)
image.save(tex, "assets/graphics/glyphs.png")
free(tex)
''', encoding="utf-8")
    write(nested / "glyphs.texturefont", {"version": 1, "source": "../graphics/glyphs.png", "characters": "P"})
    (nested / "main.bl").write_text('''import font
import fs
import system
glyphs := font.load("assets/fonts/glyphs.texturefont")
assert(font.has_glyph(glyphs, "P") and not font.has_glyph(glyphs, "Q"))
free(glyphs)
assert(fs.exists("assets/graphics/glyphs.png"))
if system.has_feature("demo") then
    assert(not fs.exists("blit.project") and not fs.exists("publish.json"))
    print("packaged demo")
else print("source game") end
''', encoding="utf-8")
    run(root, "prepare.bl")
    assert run(nested, "main.bl") == "source game"
    run(outer, "build", "--project", outer / "blit.project", error="cannot open project manifest")

    bad = nested / "blit.project"
    bad.write_text("{", encoding="utf-8")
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
        sheet = root / "assets/graphics/glyphs.png"
        sheet.rename(outer / "held.png")
        for reason in ("missing", "excluded"):
            if reason == "excluded":
                (outer / "held.png").rename(sheet)
                write(manifest, dict(project, assets={**project["assets"], "exclude": ["**/*.png"]}))
            result = subprocess.run([BLIT, "build", "--profile", "demo"], cwd=nested,
                                    capture_output=True, text=True, timeout=30)
            assert result.returncode and reason in result.stderr, result
            assert "assets/graphics/glyphs.png" in result.stderr and "assets/fonts/glyphs.texturefont" in result.stderr
        write(manifest, project)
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

print("Unified project discovery, legacy migration, texture font dependencies, and standalone compilation verified")
