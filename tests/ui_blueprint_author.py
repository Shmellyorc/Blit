import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from ui_blueprint_runtime import BLIT, ENV, PACKAGE, SOURCE, blueprint, command, make_assets
from ui_blueprint_project import designer_check


def check_long_cycle(project, workspace):
    paths = [f"assets/ui/link-{i}-{'a' * 69}.ui" for i in range(8)]
    for i, path in enumerate(paths):
        parent = paths[(i + 1) % len(paths)] if i else None
        (workspace / path).write_bytes(blueprint(parent))
    chain = " -> ".join([*paths, paths[0]])
    expected = f"ui.save_blueprint: circular UI blueprint dependency [{chain}]"
    assert len(expected) > 512
    (project / "cycle.bl").write_text(f"""import ui
draft := {{component := {json.dumps(paths[1])}}}
try
    ui.save_blueprint({json.dumps(paths[0])}, draft, root = "workspace")
    assert(false)
catch message
    assert(message == {json.dumps(expected)})
end
free(draft)
print("full blueprint cycle verified")
""", encoding="utf-8")
    assert command(BLIT, project, "cycle.bl") == "full blueprint cycle verified"
    assert (workspace / paths[0]).read_bytes() == blueprint()


def main():
    with tempfile.TemporaryDirectory(prefix="blit blueprint author ") as temporary:
        project = Path(temporary)
        if "--gpu" in sys.argv[4:]:
            make_assets(project)
            shutil.copyfile(SOURCE / "tests/scripts/ui_blueprint_author_draw.bl", project / "draw.bl")
            assert command(BLIT, project, "draw.bl") == "blueprint preview pixels and drag rendering verified"
            return
        recovery = project / "recovery"
        make_assets(recovery)
        shutil.copyfile(SOURCE / "tests/scripts/ui_blueprint_incomplete.bl", recovery / "verify.bl")
        assert command(BLIT, recovery, "verify.bl") == "incomplete authoring verified"
        workspace = project / "workspace"
        make_assets(workspace)
        assets = workspace / "assets/ui"
        assets.mkdir()
        shutil.copyfile(SOURCE / "tests/scripts/ui_blueprint_author.bl", project / "author.bl")
        assert command(BLIT, project, "author.bl") == "blueprint authoring verified"
        check_long_cycle(project, workspace)
        # The compiler recognizes only whole-property operations on typed UI receivers.
        invalid = {
            "alias": ('value := card.properties', "component properties require a property name"),
            "dictionary-member": ('card.properties.item.quantity = 5', "cannot assign into a component property snapshot"),
            "array-element": ('card.properties.items[0] = {}', "cannot assign into a component property snapshot"),
            "dynamic-index": ('card.properties["item"] = {}', "cannot assign into a component property snapshot"),
            "enum-view": ('value := card.enums', "component enums require a complete enum member"),
            "enum-type-view": ('value := card.enums.Fruit', "component enums require a complete enum member"),
            "enum-dynamic-index": ('value := card.enums["Fruit"]["RED"]', "component enums require a complete enum member"),
            "enum-type-index": ('value := card.enums.Fruit["RED"]', "component enums require a complete enum member"),
            "enum-write": ('card.enums.Fruit.RED = "red"', "component enums are read-only"),
            "enum-linked-write": ('card.nodes.first.enums.Fruit.RED = "red"', "component enums are read-only"),
            "enum-view-write": ('card.enums = {}', "component enums are read-only"),
            "linked-member": ('card.nodes.first.properties.item.quantity = 5', "cannot assign into a component property snapshot"),
        }
        for name, (statement, diagnostic) in invalid.items():
            probe = project / f"invalid-{name}.bl"
            probe.write_text(f'import ui\ncard := ui.load("unavailable.ui")\n{statement}\n', encoding="utf-8")
            result = subprocess.run([str(BLIT), "--check", str(probe)], cwd=project,
                                    env=ENV, capture_output=True, text=True, timeout=20)
            assert result.returncode != 0 and diagnostic in result.stderr, (name, result.stderr)
        # Ordinary compilation remains independent of contract metadata.
        probe = project / "property-check.bl"
        probe.write_text('import ui\ncard := ui.load("unavailable.ui")\ncard.properties.unknown = 42\nprint(card.properties.unknown)\nprint(card.enums.Unknown.MISSING)\n', encoding="utf-8")
        assert command(BLIT, project, "--check", str(probe)) == ""
        command(BLIT, workspace, *designer_check("assets/ui/hud.ui"))
        for option in ("option-default", "option-explicit"):
            command(BLIT, workspace, *designer_check(f"assets/ui/{option}.ui"))
        (workspace / "option.bl").write_text("""import ui
for path in ["assets/ui/option-default.ui", "assets/ui/option-explicit.ui"] then
    node := ui.load(path)
    assert(node.text == "First" and node.value == 0)
    free(node)
    definition := ui.blueprint(path)
    node = ui.instantiate(definition)
    assert(node.text == "First" and node.value == 0)
    free(node)
    free(definition)
end
print("default selection verified")
""", encoding="utf-8")
        assert command(BLIT, workspace, "option.bl") == "default selection verified"
        authored = assets.joinpath("hud.ui").read_bytes()
        assert int.from_bytes(authored[8:10], "little") == 2
        assert authored != assets.joinpath("copy.ui").read_bytes()
        (workspace / "main.bl").write_text("""import ui
old := ui.load("assets/ui/copy.ui")
root := ui.load("assets/ui/hud.ui")
assert(ui.text(old.refs.left.refs.caption) == "Quest")
assert(ui.text(root.refs.left.refs.caption) == "Updated")
assert(ui.text(root.nodes.right.nodes.caption) == "Updated")
assert(root.nodes.left.nodes.caption != root.nodes.right.nodes.caption)
ui.set_text(root.nodes.left.nodes.caption, "Changed")
ui.layout(root, size = vec2(160, 140))
assert(ui.text(root.nodes.right.nodes.caption) == "Updated")
opened := ui.read_blueprint("assets/ui/hud.ui")
ui.save_blueprint("assets/ui/reopened.ui", opened)
free(opened)
free(old)
free(root)
print("rebuilt blueprint loaded")
""", encoding="utf-8")
        assert command(BLIT, workspace, "main.bl") == "rebuilt blueprint loaded"
        assert assets.joinpath("reopened.ui").read_bytes() == authored
        if PACKAGE:
            program = (workspace / "main.bl").read_text(encoding="utf-8")
            package_script = program[:program.index("opened :=")] + program[program.index("free(old)"):]
            package_script += """
shared := ui.blueprint("assets/ui/shared-parent.ui")
one := ui.instantiate(shared)
two := ui.instantiate(shared)
free(shared)
assert(ui.text(one.nodes.card.nodes.caption) == "Pear")
one.nodes.card.properties.item = {title := "Orange"}
one.nodes.card.properties.kind = one.nodes.card.enums.FruitKind.RED
assert(one.nodes.card.properties.kind == "red")
assert(two.nodes.card.properties.kind == two.nodes.card.enums.FruitKind.VERDANT)
assert(ui.text(one.nodes.card.nodes.caption) == "Orange")
assert(ui.text(two.nodes.card.nodes.caption) == "Pear")
free(one)
free(two)
"""
            package_script += """
import animation
import image
animated := ui.load("assets/ui/animation-roundtrip.ui")
assert(animation.current_clip(animated.animator) == "walk")
assert(animation.speed(animated.animator) == 2)
sequence := animation.definition(animated.animator)
clip := animation.clip_info(sequence, "walk")
assert(count(clip.frames) == 2 and clip.frames[1].duration == 0.1)
assert(image.size(clip.frames[0].image) == vec2(6, 6))
assert(image.get_pixel(clip.frames[0].image, 0, 0) == #dca050)
assert(image.get_pixel(clip.frames[1].image, 0, 0) == #60b080)
free(clip)
free(sequence)
free(animated)
"""
            (workspace / "main.bl").write_text(package_script, encoding="utf-8")
            publish = {"name": "Authored Blueprint", "id": "blit.blueprint-author-fixture", "version": "1.0.0",
                       "assets": {"include": ["assets/ui/hud.ui", "assets/ui/copy.ui", "assets/ui/shared-parent.ui", "assets/ui/animation-roundtrip.ui"]}}
            manifest = workspace / "publish.json"
            manifest.write_text(json.dumps(publish), encoding="utf-8")
            player = Path(command(BLIT, workspace, "build", "--backend", "vm", "main.bl").splitlines()[-1])
            assert not list(player.parent.rglob("*.bl"))
            assert command(player, player.parent) == "rebuilt blueprint loaded"
            publish["assets"]["exclude"] = ["assets/ui/renamed.blitdefs"]
            manifest.write_text(json.dumps(publish), encoding="utf-8")
            rejected = subprocess.run([str(BLIT), "build", "--backend", "vm", "main.bl"], cwd=workspace,
                                      env=ENV, capture_output=True, text=True, encoding="utf-8", timeout=40)
            assert rejected.returncode != 0 and "required blueprint resource is excluded" in rejected.stderr
            publish["assets"]["exclude"] = ["assets/animation_sheet.png"]
            manifest.write_text(json.dumps(publish), encoding="utf-8")
            rejected = subprocess.run([str(BLIT), "build", "--backend", "vm", "main.bl"], cwd=workspace,
                                      env=ENV, capture_output=True, text=True, encoding="utf-8", timeout=40)
            assert rejected.returncode != 0 and "required blueprint resource is excluded" in rejected.stderr
            publish["assets"]["exclude"] = ["assets/face.ttf"]
            manifest.write_text(json.dumps(publish), encoding="utf-8")
            rejected = subprocess.run([str(BLIT), "build", "--backend", "vm", "main.bl"], cwd=workspace,
                                      env=ENV, capture_output=True, text=True, encoding="utf-8", timeout=40)
            assert rejected.returncode != 0 and "required blueprint resource is excluded" in rejected.stderr


if __name__ == "__main__":
    main()
