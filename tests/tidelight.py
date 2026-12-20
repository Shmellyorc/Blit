"""Check the shipped Tidelight designer project and its editable binary assets."""

from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from ui_blueprint_project import designer_check


def run(blit, project, *arguments):
    result = subprocess.run([blit, *arguments], cwd=project, capture_output=True,
                            encoding="utf-8", timeout=15)
    assert result.returncode == 0 and not result.stderr, (arguments, result.stderr)
    return result.stdout.strip()


def main():
    blit = Path(sys.argv[1]).resolve()
    example = Path(sys.argv[2]).resolve() / "examples" / "tidelight"
    with tempfile.TemporaryDirectory(prefix="blit tidelight designer ") as temporary:
        project = Path(temporary) / "Tidelight Survey"
        shutil.copytree(example, project)
        assets = [path.relative_to(example) for path in sorted((example / "assets").rglob("*"))
                  if path.suffix in {".ui", ".uitheme"}]
        assert len(assets) == 6
        for path in assets:
            (project / path).unlink()
        (project / "assets/art/plates.png").unlink()
        assert run(blit, project, "--debug-memory", "author.bl") == "Tidelight designer assets rebuilt"
        for path in assets:
            assert (project / path).read_bytes() == (example / path).read_bytes(), path
        run(blit, project, *designer_check("assets/ui/hud.ui"))
        run(blit, project, *designer_check("assets/ui/inventory.ui"))

        (project / "inspect.test.bl").write_text("""import ui
project := ui.open_project("blit.project")
index := ui.project_assets(project)
assert(project.settings.preview.width == 960 and count(index.issues) == 0)
assert(count(index.assets) == 7)
hud := ui.read_blueprint("assets/ui/hud.ui")
navigation := hud.children[0].children[4].children[0]
assert(navigation.children[3].component == "assets/ui/components/quest.ui")
assert(navigation.children[4].component == navigation.children[3].component)
assert(navigation.children[3].properties.name == "samples")
assert(navigation.children[4].properties.name == "relay")
inventory := ui.read_blueprint("assets/ui/inventory.ui")
lanes := inventory.children[0].children[1].children
assert(lanes[0].children[1].item_template.component == "assets/ui/components/cargo.ui")
assert(lanes[1].children[1].item_template.component == lanes[0].children[1].item_template.component)
free(inventory)
free(hud)
free(index)
free(project)
""", encoding="utf-8")
        run(blit, project, "--debug-memory", "inspect.test.bl")


if __name__ == "__main__":
    main()
