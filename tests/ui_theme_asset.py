import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

from ui_blueprint_project import designer_check

from ui_blueprint_runtime import BLIT, ENV, PACKAGE, SOURCE, command, make_assets


def reject(program, directory, expected, *args):
    result = subprocess.run([str(program), *args], cwd=directory, env=ENV, capture_output=True,
                            text=True, encoding="utf-8", timeout=30)
    assert result.returncode != 0 and expected in result.stderr, result.stderr


def author(project):
    make_assets(project)
    for name in ("hud.ui", "invalid.ui", "row.ui", "component.ui"):
        (project / "assets" / name).unlink()
    (project / "publish.json").write_text(json.dumps({
        "name": "Theme Fixture", "id": "org.blit.theme-fixture", "version": "1.0.0",
        "assets": {"include": ["assets/station.ui"]},
    }), encoding="utf-8")
    shutil.copyfile(SOURCE / "tests/scripts/ui_theme_asset_author.bl", project / "author.test.bl")
    assert command(BLIT, project, "author.test.bl") == "UI theme asset authored and round-tripped"
    bytes_ = (project / "assets/station.uitheme").read_bytes()
    assert bytes_ == (project / "assets/roundtrip.uitheme").read_bytes()
    magic, version, flags, length, checksum = struct.unpack_from("<8sHHII", bytes_)
    assert (magic, version, flags, length, checksum) == (b"BLITUT\0\0", 1, 0, len(bytes_) - 20, zlib.crc32(bytes_[20:]))
    alignment = (project / "assets/alignment.uitheme").read_bytes()
    assert alignment == (project / "assets/alignment-roundtrip.uitheme").read_bytes()
    assert struct.unpack_from("<H", alignment, 8)[0] == 2
    return bytes_


def editing_trace(project):
    project = project / "editing"
    project.mkdir()
    (project / "assets").mkdir()
    (project / "author.test.bl").write_text("""import image
import ui

atlas := image.create(7, 3, #ffffff)
for y in 3 then
    image.set_pixel(atlas, 2, y, #fe321c)
    image.set_pixel(atlas, 3, y, #2ce8a1)
    image.set_pixel(atlas, 4, y, #136df0)
end
image.save(atlas, "assets/band.png")
free(atlas)
band := ninepatch(rect(2, 0, 3, 3), rect(1, 0, 1, 0))
draft := {rules := [{control := ui.control.ALL, parts := [
    {part := ui.part.SELECTION, state := ui.state.SELECTED, image := "assets/band.png", patch := band},
    {part := ui.part.COMPOSITION, state := ui.state.FOCUSED, image := "assets/band.png", patch := band},
]}]}
ui.save_theme("assets/editor.uitheme", draft)
free(draft)
""", encoding="utf-8")
    assert command(BLIT, project, "author.test.bl") == ""

    def key(code, modifiers=0):
        return struct.pack("<BHHB", 1, code, modifiers, 0) + struct.pack("<BHHB", 2, code, modifiers, 0)

    def preedit(text, start=-1, length=-1):
        text = text.encode()
        return struct.pack("<BHii", 7, len(text), start, length) + text

    def frame(count, events, position=None):
        x, y = position or (0, 0)
        return struct.pack("<QHBBdddddd", 16666667, count, int(position is not None), 0, x, y, 0, 0, 0, 0) + events

    committed = "日本".encode()
    trace = project / "editing.inp"
    trace.write_bytes(b"BLITINPT\x02\0\0\0"
                      + frame(6, key(74) + key(79) + key(79, 1))
                      + frame(1, preedit("é漢", 2, 1))
                      + frame(1, preedit("é漢", 0, 0))
                      + frame(3, struct.pack("<BH", 5, len(committed)) + committed + key(40))
                      + frame(2, key(40))
                      + frame(1, preedit("森"))
                      + frame(3, key(74) + preedit("kéa yéa zéa féa", 1, 3))
                      + frame(1, preedit(""))
                      + frame(1, b"\x03\x01", (5, 48))
                      + frame(0, b"", (36, 48))
                      + frame(1, b"\x04\x01", (36, 48))
                      + frame(2, key(74))
                      + frame(6, key(74) + key(79) * 2)
                      + frame(6, key(79) * 3)
                      + frame(2, key(4, 0x40))
                      + frame(1, preedit("MMMM"))
                      + frame(1, preedit("é", 1, 1))
                      + frame(2, key(4, 0x40))
                      + frame(2, key(74))
                      + frame(2, key(79, 1)) * 4)
    script = "editing.bl"
    expected = "Retained text editing paint verified"
    shutil.copyfile(SOURCE / "tests/scripts/ui_editing_draw.bl", project / script)
    assert command(BLIT, project, "--replay-input", trace, script) == expected
    if PACKAGE:
        (project / "publish.json").write_text(json.dumps({
            "name": "Editor Skin Fixture", "id": "org.blit.editor-skin-fixture", "version": "1.0.0",
        }), encoding="utf-8")
        packaged = Path(command(BLIT, project, "build", "--backend", "vm", script).splitlines()[-1])
        assert not list(packaged.parent.rglob("*.bl"))
        assert command(packaged, packaged.parent, "--blit-replay-input", trace) == expected


def chrome_trace(project):
    press, release = bytes((3, 1)), bytes((4, 1))
    frames = [
        (62, 50, press), (62, 50, release), (62, 50, b""), (62, 50, press), (62, 85, b""), (10, 50, release),
        (62, 50, press), (62, 50, b""), (62, 50, release), (220, 144, b""),
        (46, 10, press), (46, 40, b""), (46, 40, release), (46, 10, press), (46, 10, release), (220, 160, b""),
        (170, 132, b""), (170, 132, press), (188, 146, b""), (188, 146, release),
        (178, 61, b""), (178, 61, press), (23, 34, b""), (23, 34, release), (178, 61, press + release),
    ]
    frames += [(80, 15, b""), (80, 15, press), (80, 15, release), (229, 170, b""),
               (80, 15, press), (80, 15, release)] * 5
    trace = project / "chrome.inp"
    trace.write_bytes(b"BLITINPT\x01\0\0\0" + b"".join(
        struct.pack("<QHBBdddddd", 16666667, len(event) // 2, 1, 0, x, y, 0, 0, 0, 0) + event
        for x, y, event in frames
    ))
    shutil.copyfile(SOURCE / "tests/scripts/ui_chrome_draw.bl", project / "chrome.bl")
    assert command(BLIT, project, "--replay-input", trace, "chrome.bl") == "Retained tab, fold, window and toggle skins verified"


def swatch_trace(project):
    project = project / "swatch"
    (project / "assets").mkdir(parents=True)
    script = "main.bl"
    shutil.copyfile(SOURCE / "tests/scripts/ui_swatch_draw.bl", project / script)
    (project / "publish.json").write_text(json.dumps({
        "name": "Swatch Fixture", "id": "org.blit.swatch-fixture", "version": "1.0.0",
        "assets": {"include": ["assets/swatch.ui", "assets/frame.ui"]},
    }), encoding="utf-8")
    command(BLIT, project, script, "--", "author")
    press, release = bytes((3, 1)), bytes((4, 1))
    trace = project / "swatch.inp"
    frames = [(199, 179, b""), (10, 10, b""), (10, 10, press), (199, 179, release)]
    # Each release supplies the final movement before any intervening update.
    frames += [(102, 52, b""), (102, 52, press), (50, 98, release),
               (108, 171, b""), (108, 171, press), (133, 171, release)]
    trace.write_bytes(b"BLITINPT\x01\0\0\0" + b"".join(
        struct.pack("<QHBBdddddd", 16666667, len(event) // 2, 1, 0, x, y, 0, 0, 0, 0) + event
        for x, y, event in frames
    ))
    expected = "Swatch foreground, separator and window frame skins verified"
    assert command(BLIT, project, "--replay-input", trace, script) == expected
    if PACKAGE:
        packaged = Path(command(BLIT, project, "build", "--backend", "vm", script).splitlines()[-1])
        assert not list(packaged.parent.rglob("*.bl"))
        assert command(packaged, packaged.parent, "--blit-replay-input", trace) == expected


def texturebutton_trace(project):
    project = project / "texture-button"
    (project / "assets").mkdir(parents=True)
    script = "main.bl"
    expected = "Texture button modes, pixels and hit bounds verified"
    shutil.copyfile(SOURCE / "tests/scripts/ui_texturebutton_draw.bl", project / script)
    command(BLIT, project, script, "--", "author")
    press, release = bytes((3, 1)), bytes((4, 1))
    frames = [(1, 1, b""), (1, 1, press), (1, 1, release), (24, 24, b""), (1, 1, press), (1, 1, release)]
    trace = project / "button.inp"
    trace.write_bytes(b"BLITINPT\x01\0\0\0" + b"".join(
        struct.pack("<QHBBdddddd", 16666667, int(bool(event)), 1, 0, x, y, 0, 0, 0, 0) + event
        for x, y, event in frames
    ))
    for arguments in ((), ("--", "explicit"), ("--", "intrinsic")):
        assert command(BLIT, project, "--debug-memory", "--replay-input", trace, script, *arguments) == expected
    if PACKAGE:
        (project / "publish.json").write_text(json.dumps({
            "name": "Texture Button Fixture", "id": "org.blit.texture-button-fixture", "version": "1.0.0",
            "assets": {"include": ["assets/button.ui"]},
        }), encoding="utf-8")
        packaged = Path(command(BLIT, project, "build", "--backend", "vm", script).splitlines()[-1])
        assert not list(packaged.parent.rglob("*.bl"))
        assert command(packaged, packaged.parent, "--blit-replay-input", trace) == expected


def range_skin_trace(project):
    project = project / "range-skins"
    (project / "assets").mkdir(parents=True)
    script = "main.bl"
    expected = "Range capture and part skin states verified"
    shutil.copyfile(SOURCE / "tests/scripts/ui_range_skins.bl", project / script)
    command(BLIT, project, script, "--", "author")
    press, release = bytes((3, 1)), bytes((4, 1))
    bar = [(10, b""), (10, press), (60, b""), (60, release), (128, b""),
           (90, b""), (90, press), (60, release), (60, press), (70, b""), (128, release),
           (110, b""), (110, press), (110, release)]
    slider = [(90, b""), (90, press), (60, release), (60, press), (128, release)]
    picker = [(90, 46, b""), (90, 46, press), (140, 72, b""), (154, 72, release),
              (154, 46, b""), (154, 46, press), (211, 174, b""), (104, 46, release), (104, 46, b"")]
    def entry(x, y, value):
        encoded = value.encode("ascii")
        return [(x, y, press), (x, y, release), (x, y, struct.pack("<BH", 5, len(encoded)) + encoded),
                (x, y, struct.pack("<BHHB", 1, 40, 0, 0)), (x, y, struct.pack("<BHHB", 2, 40, 0, 0))]

    exact_entry = (entry(120, 16, "#12ab34cd") + entry(35, 46, "17") + entry(35, 72, "255")
                   + entry(35, 98, "0") + entry(35, 124, "127") + entry(35, 124, "999")
                   + [(35, 124, struct.pack("<BHHB", 1, 41, 0, 0)), (35, 124, struct.pack("<BHHB", 2, 41, 0, 0))]
                   + entry(120, 16, "#1234567")
                   + [(120, 16, struct.pack("<BHHB", 1, 41, 0, 0)), (120, 16, struct.pack("<BHHB", 2, 41, 0, 0))]
                   + entry(120, 16, "334455") + [(90, 46, press), (90, 46, release),
                                                  (90, 46, struct.pack("<BHHB", 1, 79, 0, 0)),
                                                  (90, 46, struct.pack("<BHHB", 2, 79, 0, 0))])
    cases = {
        "horizontal": [(x, 10, event) for x, event in bar],
        "vertical": [(10, y, event) for y, event in bar],
        "slider": [(x, 10, event) for x, event in slider],
        "picker": picker,
        "picker-popup": [(x, y + 24, event) for x, y, event in picker],
        "entry": exact_entry,
        "entry-popup": [(x, y + 24, event) for x, y, event in exact_entry],
    }
    traces = {}
    for mode, frames in cases.items():
        trace = project / f"{mode}.inp"
        trace.write_bytes(b"BLITINPT\x01\0\0\0" + b"".join(
            struct.pack("<QHBBdddddd", 16666667, bool(event), 1, 0, x, y, 0, 0, 0, 0) + event
            for x, y, event in frames
        ))
        traces[mode] = trace
        assert command(BLIT, project, "--debug-memory", "--replay-input", trace, script, "--", mode) == expected
    if PACKAGE:
        (project / "publish.json").write_text(json.dumps({
            "name": "Range Skin Fixture", "id": "org.blit.range-skin-fixture", "version": "1.0.0",
            "assets": {"include": ["assets/ranges.uitheme"]},
        }), encoding="utf-8")
        packaged = Path(command(BLIT, project, "build", "--backend", "vm", script).splitlines()[-1])
        assert not list(packaged.parent.rglob("*.bl"))
        for mode, trace in traces.items():
            assert command(packaged, packaged.parent, "--blit-replay-input", trace, "--", mode) == expected


def collection_state_trace(project):
    project = project / "collection-states"
    (project / "assets").mkdir(parents=True)
    script = "main.bl"
    expected = "Collection capture and row skin states verified"
    shutil.copyfile(SOURCE / "tests/scripts/ui_collection_state_draw.bl", project / script)
    command(BLIT, project, script, "--", "author")
    press, release = bytes((3, 1)), bytes((4, 1))
    down = struct.pack("<BHHB", 1, 81, 0, 0) + struct.pack("<BHHB", 2, 81, 0, 0)
    up = struct.pack("<BHHB", 1, 82, 0, 0) + struct.pack("<BHHB", 2, 82, 0, 0)
    frames = [(8, 1, press), (8, 2, down), (28, 0, b""), (28, 1, release),
              (72, 1, press), (8, 0, b""), (8, 1, release),
              (8, 1, press), (8, 1, release), (72, 2, down),
              (28, 1, press), (28, 2, up), (28, 1, release)]
    expander = [(50, b""), (50, press), (8, b""), (8, release),
                (8, press), (50, b""), (50, release),
                (8, press), (50, b""), (8, b""), (8, release), (8, b""),
                (50, b""), (50, press), (50, release), (8, b"")]
    samples = ([(80, y, count, events, 0) for y, count, events in frames * 3] +
               [(x, 8, bool(events), events, 0) for x, events in expander] +
               [(80, 12, bool(events), events, wheel)
                for wheel, events in [(0, b""), (-1, b""), (0, press), (0, release)] * 3])
    trace = project / "rows.inp"
    trace.write_bytes(b"BLITINPT\x01\0\0\0" + b"".join(
        struct.pack("<QHBBdddddd", 16666667, count, 1, 0, x, y, 0, 0, 0, wheel) + events
        for x, y, count, events, wheel in samples
    ))
    assert command(BLIT, project, "--debug-memory", "--replay-input", trace, script) == expected
    if PACKAGE:
        (project / "publish.json").write_text(json.dumps({
            "name": "Collection State Fixture", "id": "org.blit.collection-state-fixture", "version": "1.0.0",
            "assets": {"include": ["assets/rows.uitheme"]},
        }), encoding="utf-8")
        packaged = Path(command(BLIT, project, "build", "--backend", "vm", script).splitlines()[-1])
        assert not list(packaged.parent.rglob("*.bl"))
        assert command(packaged, packaged.parent, "--blit-replay-input", trace) == expected


def menu_skin_trace(project):
    project = project / "menu-states"
    (project / "assets").mkdir(parents=True)
    script = "main.bl"
    expected = "Retained menu capture and skin states verified"
    shutil.copyfile(SOURCE / "tests/scripts/ui_menu_skin_draw.bl", project / script)
    command(BLIT, project, script, "--", "author")
    press, release = bytes((3, 1)), bytes((4, 1))
    down = struct.pack("<BHHB", 1, 81, 0, 0) + struct.pack("<BHHB", 2, 81, 0, 0)
    frames = [(34, 1, press), (34, 3, down + release), (60, 1, press), (60, 1, release)]
    trace = project / "menu.inp"
    trace.write_bytes(b"BLITINPT\x01\0\0\0" + b"".join(
        struct.pack("<QHBBdddddd", 16666667, count, 1, 0, 16, y, 0, 0, 0, 0) + events
        for y, count, events in frames
    ))
    assert command(BLIT, project, "--debug-memory", "--replay-input", trace, script) == expected
    if PACKAGE:
        (project / "publish.json").write_text(json.dumps({
            "name": "Menu State Fixture", "id": "org.blit.menu-state-fixture", "version": "1.0.0",
            "assets": {"include": ["assets/menu.uitheme"]},
        }), encoding="utf-8")
        packaged = Path(command(BLIT, project, "build", "--backend", "vm", script).splitlines()[-1])
        assert not list(packaged.parent.rglob("*.bl"))
        assert command(packaged, packaged.parent, "--blit-replay-input", trace) == expected


def main():
    with tempfile.TemporaryDirectory(prefix="blit binary UI theme ") as temporary:
        project = Path(temporary)
        original = author(project)
        if "--gpu" in sys.argv[4:]:
            shutil.copyfile(SOURCE / "tests/scripts/ui_theme_asset_draw.bl", project / "draw.bl")
            trace = bytearray(b"BLITINPT") + bytearray((1, 0, 0, 0))
            press, release = bytes((3, 1)), bytes((4, 1))
            events = [
                (86, 6, b""), (86, 6, press), (86, 20, b""), (86, 20, release), (86, 20, press), (86, 20, release),
                (120, 42, b""), (120, 42, press), (120, 70, b""), (120, 70, release),
            ]
            for y in (35, 35, 70):
                events.extend([
                    (199, 190, b""), (100, y, b""), (100, y, press), (199, 190, b""), (199, 190, release),
                ])
            events.extend([
                (80, 45, b""), (80, 45, press), (100, 45, b""), (100, 45, release), (170, 100, b""),
                (80, 55, b""), (80, 55, press), (185, 95, b""), (185, 95, release),
            ])
            for x, y, event in events:
                trace.extend(struct.pack("<QHBBdddddd", 16666667, bool(event), 1, 0, x, y, 0, 0, 0, 0))
                trace.extend(event)
            (project / "spin.inp").write_bytes(trace)
            assert command(BLIT, project, "--replay-input", "spin.inp", "draw.bl") == "UI theme preview and runtime pixels matched"
            editing_trace(project)
            chrome_trace(project)
            swatch_trace(project)
            texturebutton_trace(project)
            range_skin_trace(project)
            collection_state_trace(project)
            menu_skin_trace(project)
            return

        script = (SOURCE / "tests/scripts/ui_theme_asset_load.bl").read_text(encoding="utf-8")
        (project / "main.bl").write_text(script, encoding="utf-8")
        expected = "UI theme loaded and inherited"
        assert command(BLIT, project, "main.bl") == expected
        theme = project / "assets/station.uitheme"
        theme.write_bytes(original[:-1] + bytes((original[-1] ^ 1,)))
        reject(BLIT, project, "UI theme checksum failed", "main.bl")
        theme.write_bytes(original[:8] + b"\x03\0" + original[10:])
        reject(BLIT, project, "unsupported UI theme version", "main.bl")
        bad = bytes((1, 255)) + original[22:]
        theme.write_bytes(original[:12] + struct.pack("<II", len(bad), zlib.crc32(bad)) + bad)
        reject(BLIT, project, "invalid UI theme control selector", "main.bl")
        escaped = original[20:].replace(b"assets/atlas.bmp", b"../zzz/atlas.bmp")
        assert escaped != original[20:]
        theme.write_bytes(original[:12] + struct.pack("<II", len(escaped), zlib.crc32(escaped)) + escaped)
        reject(BLIT, project, "invalid project-relative UI theme resource", "main.bl")
        theme.write_bytes(original)

        atlas = project / "assets/atlas.bmp"
        moved = atlas.with_suffix(".moved")
        atlas.rename(moved)
        reject(BLIT, project, "assets/station.ui -> assets/station.uitheme -> assets/atlas.bmp",
               *designer_check("assets/station.ui"))
        (project / "repair.bl").write_text("""import ui
draft := ui.read_theme("assets/station.uitheme")
preview := ui.preview_theme(draft, repair_from = draft)
button := ui.button("Repair preview")
ui.set_theme(button, preview)
free(draft)
free(preview)
ui.layout(button)
free(button)
print("Theme repair preview prepared")
""", encoding="utf-8")
        repaired = subprocess.run([BLIT, "--debug-memory", "repair.bl"], cwd=project, env=ENV, capture_output=True,
                                  text=True, encoding="utf-8", timeout=30)
        assert repaired.returncode == 0 and repaired.stdout.strip() == "Theme repair preview prepared" and not repaired.stderr, repaired
        atlas.write_bytes(b"Not an image")
        reject(BLIT, project, "assets/atlas.bmp", "repair.bl")
        moved.replace(atlas)
        command(BLIT, project, *designer_check("assets/station.ui"))

        if PACKAGE:
            player = Path(command(BLIT, project, "build", "--backend", "vm", "main.bl").splitlines()[-1])
            assert not list(player.parent.rglob("*.bl"))
            assert command(player, player.parent) == expected
            manifest = project / "publish.json"
            publish = json.loads(manifest.read_text(encoding="utf-8"))
            publish["assets"]["exclude"] = ["assets/atlas.bmp"]
            manifest.write_text(json.dumps(publish), encoding="utf-8")
            reject(BLIT, project, "assets/station.uitheme -> assets/atlas.bmp", "build", "--backend", "vm", "main.bl")
            (project / "xpack.json").write_text(json.dumps({
                "name": "Theme Fixture", "id": "org.blit.mounted-theme", "version": "1.0.0",
                "game": "org.blit.theme-test", "mount": "addons/station",
                "assets": {"include": ["assets/station.ui"]},
            }), encoding="utf-8")
            archive = Path(command(BLIT, project, "build", "--xpack").splitlines()[-1])
            mounted = project / "mounted"
            mounted.mkdir()
            shutil.copyfile(archive, mounted / "station.xpack")
            (mounted / "publish.json").write_text(json.dumps({
                "name": "Mounted UI Theme", "id": "org.blit.theme-test", "version": "1.0.0",
            }), encoding="utf-8")
            mount_code = 'import xpack\npack := xpack.mount("station.xpack")\n'
            (mounted / "main.bl").write_text(mount_code + script.replace('"assets/', '"addons/station/assets/') +
                                             "\nxpack.unmount(pack)\n", encoding="utf-8")
            assert command(BLIT, mounted, "main.bl") == expected
            player = Path(command(BLIT, mounted, "build", "--backend", "vm", "main.bl").splitlines()[-1])
            shutil.copyfile(archive, player.parent / "station.xpack")
            assert command(player, player.parent) == expected

        (project / "warm.bl").write_text("""import fs
import ui
definition := ui.blueprint("assets/station.ui")
fs.remove("assets/station.ui")
fs.remove("assets/station.uitheme")
fs.remove("assets/atlas.bmp")
fs.remove("assets/face.ttf")
first := ui.instantiate(definition)
second := ui.instantiate(definition)
free(definition)
ui.layout(first)
ui.layout(second)
assert(ui.bounds(first.refs.alarm).width == 46 and ui.bounds(second.refs.caption).width == 42)
free(first)
free(second)
print("prepared UI theme reused")
""", encoding="utf-8")
        assert command(BLIT, project, "warm.bl") == "prepared UI theme reused"


if __name__ == "__main__":
    main()
