import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib


BLIT, EMITTER, PLAYER, PROJECT = [Path(value).resolve() for value in sys.argv[1:5]]


def command(program, *args, status=0):
    result = subprocess.run([program, *args], capture_output=True, timeout=12)
    assert result.returncode == status, result
    return result


def check_crc(data):
    return data[:-4] + struct.pack("<I", zlib.crc32(data[:-4]))


with tempfile.TemporaryDirectory(prefix="blit images ") as name:
    temporary = Path(name)
    sources = temporary / "author sources ζ"
    sources.mkdir()
    assetless = temporary / "player"
    assetless.mkdir()
    (sources / "stages").mkdir()
    (sources / "library.bl").write_text("""export count : number
export readiness := enum { READY = -9 }
export model := dict { position : vec2 values : array[byte] }
export fn model.create(x : number) -> model
    return model { position = vec2(x, 0) }
end
""", encoding="utf-8")
    stage = """import "/library.bl" as library
visits := 0
fn enter()
    library.count += 1
end
fn update(delta : number)
    visits += 1
    print("stage", visits, library.count, delta)
end
"""
    for layer in ("first", "second"):
        (sources / "stages" / f"{layer}.bl").write_text(stage, encoding="utf-8")

    entry = sources / "main.bl"
    entry.write_text("""// This source-only comment must stay out of the compiled image.
import scene
import "/library.bl" as library
state := enum { READY, STOPPED = 3 }
record := dict { count : int = 7, label := "value" }
instance := record { label = "text" }
assert(instance.count == 7)
print(instance.label, type(state.READY))
print(library.readiness.READY)
free(instance)
blank : library.model
assert(blank.position == vec2(0, 0) and count(blank.values) == 0)
free(blank)
project := library.model.create(17)
assert(project.position == vec2(17, 0) and count(project.values) == 0)
free(project)

one := scene.add("stages/first.bl")
two := scene.add("stages/second.bl")
scene.flush()
assert(scene.alive(one) and scene.alive(two) and library.count == 2)
scene.update(0.25)
scene.remove(one)
scene.flush()
scene.update(0.5)
scene.clear()
""", encoding="utf-8")
    baseline = command(BLIT, "--virtual-time", entry)
    assert not baseline.stderr and baseline.stdout.count(b"stage ") == 3, baseline
    assert b"readiness.READY" in baseline.stdout, baseline
    image = assetless / "main.blc"
    alternate = assetless / "other.blc"
    command(EMITTER, "--debug", entry, image, "stages/first.bl", "stages/second.bl")
    command(EMITTER, "--debug", entry, alternate, "stages/first.bl", "stages/second.bl")
    raw = image.read_bytes()
    assert raw == alternate.read_bytes() and raw.startswith(b"BLITBC\r\n")
    assert struct.unpack_from("<I", raw, 8)[0] == 4
    assert b"This source-only comment" not in raw and str(sources).encode() not in raw
    shutil.rmtree(sources)
    assert not list(assetless.rglob("*.bl"))
    reproduced = command(PLAYER, "--virtual-time", "--bytecode", image)
    assert reproduced.stdout == baseline.stdout and not reproduced.stderr, reproduced

    prior_count = 1010  # Version 4 native table before ui.scroll_limit.
    for table_size in (prior_count, 1027):  # Also accept the table before static geometry.
        prior_image = bytearray(raw)
        struct.pack_into("<I", prior_image, 12, table_size)
        alternate.write_bytes(check_crc(prior_image))
        prior = command(PLAYER, "--virtual-time", "--bytecode", alternate)
        assert prior.stdout == baseline.stdout and not prior.stderr, prior

    new_native = temporary / "scroll_limit.bl"
    new_native.write_text("""import ui
node := ui.scroll()
assert(ui.scroll_limit(node) == vec2(0, 0))
free(node)
""", encoding="utf-8")
    command(EMITTER, new_native, alternate)
    newest = bytearray(alternate.read_bytes())
    struct.pack_into("<I", newest, 12, prior_count)
    alternate.write_bytes(check_crc(newest))
    result = command(PLAYER, "--diagnostics=json", "--bytecode", alternate, status=1)
    diagnostic = json.loads(result.stderr)
    assert diagnostic["code"] == "BL4002" and "identifier is unavailable" in diagnostic["message"], result

    for filename in ("foundation", "closures", "coroutines", "packed_records", "signals", "binary",
                     "convert", "switch", "defaults", "factories", "value_display", "easing", "tween", "pathfinding",
                     "particles", "ui_layout", "ui_retained_rows", "compression", "noise", "tilemap_edit", "game_values"):
        entry = PROJECT / ("examples" if filename == "foundation" else "tests/scripts") / f"{filename}.bl"
        local = assetless / f"{filename}.blc"
        command(EMITTER, entry, local)
        expected = command(BLIT, "--virtual-time", entry)
        played = command(PLAYER, "--virtual-time", "--bytecode", local)
        assert played.stdout == expected.stdout and not played.stderr, played

    room_sources = temporary / "room-source"
    room_sources.mkdir()
    room_entry = room_sources / "tile_rooms.bl"
    shutil.copyfile(PROJECT / "tests/scripts/tile_rooms.bl", room_entry)
    shutil.copyfile(PROJECT / "tests/modules/tile_import_assets.bl", room_sources / "tile_import_assets.bl")
    room_player = temporary / "room-player"
    shutil.copytree(PROJECT / "tests/fixtures/tilemaps", room_player / "maps")
    (room_player / "maps/art").mkdir()
    room_image = room_player / "rooms.blc"
    command(EMITTER, "--debug", room_entry, room_image)
    shutil.rmtree(room_sources)
    assert not list(room_player.rglob("*.bl"))
    played = command(PLAYER, "--bytecode", room_image)
    assert played.stdout.replace(b"\r\n", b"\n") == b"tile_rooms verified\n" and not played.stderr, played

    pick_entry = temporary / "pick.bl"
    pick_image = assetless / "pick.blc"
    pick_source = """import ui
node := ui.button("Pick")
root := ui.panel(node, size = vec2(100, 60))
ui.layout(root)
assert(ui.pick(root, vec2(3, 3)) == node)
free(root)
"""
    pick_entry.write_text(pick_source, encoding="utf-8")
    command(EMITTER, pick_entry, pick_image)
    known = bytearray(pick_image.read_bytes())
    for preceding_count, introduced in (
        (1015, "assert(ui.get_tooltip(node) == nil)"),
        (1016, "assert(ui.item_row(root) == nil)"),
        (1017, "assert(ui.visible_bounds(root) == rect(0, 0, 100, 60))"),
    ):
        struct.pack_into("<I", known, 12, preceding_count)
        pick_image.write_bytes(check_crc(known))
        assert not command(PLAYER, "--bytecode", pick_image).stderr
        pick_entry.write_text(pick_source.replace("free(root)", introduced + "\nfree(root)"), encoding="utf-8")
        command(EMITTER, pick_entry, pick_image)
        known = bytearray(pick_image.read_bytes())
        struct.pack_into("<I", known, 12, preceding_count)
        pick_image.write_bytes(check_crc(known))
        result = command(PLAYER, "--bytecode", pick_image, status=1)
        assert b"native identifier is unavailable in this compiled image version" in result.stderr, result
    pick_entry.write_text(pick_source.replace("free(root)", "guides := ui.alignment_guides(node)\nfree(guides)\nfree(root)"),
                          encoding="utf-8")
    command(EMITTER, pick_entry, pick_image)
    introduced = bytearray(pick_image.read_bytes())
    struct.pack_into("<I", introduced, 12, 1017)
    pick_image.write_bytes(check_crc(introduced))
    result = command(PLAYER, "--bytecode", pick_image, status=1)
    assert b"native identifier is unavailable in this compiled image version" in result.stderr, result

    corrupt = assetless / "bad.blc"
    legacy = bytearray(raw)
    struct.pack_into("<I", legacy, 8, 1)
    previous = bytearray(raw)
    struct.pack_into("<I", previous, 8, 2)
    unsupported = bytearray(raw)
    struct.pack_into("<I", unsupported, 8, 1000)
    wrong_engine_table = bytearray(raw)
    struct.pack_into("<II", wrong_engine_table, 8, 3, 740)
    for broken, fragment in ((raw[:-2], "checksum"), (check_crc(legacy), "version"), (check_crc(previous), "version"),
                             (check_crc(unsupported), "version"),
                             (check_crc(wrong_engine_table), "version"),
                             (check_crc(raw[:50] + raw[-4:]), "table cannot fit"),
                             (check_crc(raw[:-5] + raw[-4:]), "truncated"),
                             (check_crc(raw[:-4] + b"extra" + raw[-4:]), "trailing")):
        corrupt.write_bytes(broken)
        result = command(PLAYER, "--diagnostics=json", "--bytecode", corrupt, status=1)
        assert not result.stdout, result
        diagnostic = json.loads(result.stderr)
        assert diagnostic["code"] == "BL4002" and fragment in diagnostic["message"], result

    for contents in ('data := {}\nassert(not data.contains("missing"))\nfree(data)\n',
                     'import math\nassert(math.sqrt(4) == 2)\n',
                     'import grid\nassert(grid.connectivity.ALL == grid.connectivity.ALL)\n',
                     'state := enum { READY }\nassert(state.contains(state.READY))\n'):
        newer_source = temporary / "version_4.bl"
        newer_source.write_text(contents, encoding="utf-8")
        command(EMITTER, newer_source, corrupt)
        wrong_operation = bytearray(corrupt.read_bytes())
        struct.pack_into("<IIII", wrong_operation, 8, 3, 739, 48, 100)
        corrupt.write_bytes(check_crc(wrong_operation))
        result = command(PLAYER, "--diagnostics=json", "--bytecode", corrupt, status=1)
        diagnostic = json.loads(result.stderr)
        assert diagnostic["code"] == "BL4002" and "identifier is unavailable" in diagnostic["message"], result

    failing = temporary / "fault.bl"
    failing.write_text('fn worker()\n\tprint("😀") assert(false, "image trace")\nend\nworker()\n',
                       encoding="utf-8")
    encoded = assetless / "fault.blc"
    command(EMITTER, failing, encoded)
    text_failure = command(BLIT, "--diagnostics=json", failing, status=1)
    failing.unlink()
    image_failure = command(PLAYER, "--diagnostics=json", "--bytecode", encoded, status=1)
    assert text_failure.stdout == image_failure.stdout
    assert image_failure.stdout.replace(b"\r\n", b"\n") == "😀\n".encode("utf-8")
    expected = json.loads(text_failure.stderr)
    proved = json.loads(image_failure.stderr)
    assert proved["code"] == expected["code"] and proved["location"]["start"] == expected["location"]["start"], proved
    assert [frame["function"] for frame in proved["trace"]] == ["worker", "<module>"], proved

    nm = shutil.which("nm")
    if nm and sys.platform.startswith("linux"):
        symbols = {line.split()[-1] for line in command(nm, PLAYER).stdout.splitlines() if line.split()}
        for name in (b"program_load", b"program_compile", b"program_stage_scene", b"parse_source", b"lexer_next"):
            assert name not in symbols, name

print("Portable compiled images, isolated scene entries, source maps and compiler-free player verified")
