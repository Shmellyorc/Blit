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
locations := dict[vec2, bool] { vec2(1, 7) := true }
states := dict[enum, array] { state.READY := [7], library.readiness.READY := [9] }
assert(locations[vec2(1, 7)] and states[state.READY][0] == 7)
assert(count(states) == 2 and states[library.readiness.READY][0] == 9)
free(states)
free(locations)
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

    addition = temporary / "addition.bl"
    for expression, expected in (('print(20 + 22)', 0), ('print("a" + "b")', 2),
                                 ('s := "a" s += "b" print(s)', 2),
                                 ('a : any = "a" b : any = "b" print(a + b)', 2)):
        addition.write_text(expression, encoding="utf-8")
        for debug in (False, True):
            command(EMITTER, *(["--debug"] if debug else []), addition, alternate)
            flags, = struct.unpack_from("<I", alternate.read_bytes(), 24)
            assert flags == expected | int(debug), (expression, flags)
            assert command(PLAYER, "--bytecode", alternate).stdout.strip() == (b"ab" if expected else b"42")
    addition.unlink()

    method = temporary / "method.bl"
    for version, default, argument in ((5, "", "2"), (6, " = 2", "")):
        method.write_text(f"""counter := dict {{ value : int }}
(self : counter) fn add_to(amount : int{default}) -> int
    return self.value + amount
end
item := counter(value = 40)
print(item.add_to({argument}))
free(item)
""", encoding="utf-8")
        command(EMITTER, method, alternate)
        method.unlink()
        assert struct.unpack_from("<I", alternate.read_bytes(), 8)[0] == version
        played = command(PLAYER, "--bytecode", alternate)
        assert played.stdout.splitlines() == [b"42"] and not played.stderr, played

    source = """region "Game" then
region "Imports" then
import "rules" as rules
endregion
state := dict { total : int }
region "Empty" then endregion
(self : state) fn next(region : int) -> int
    region "Setup" then
        items := [region]
        defer free(items)
        defer then self.total += 10 end
    endregion
    for item in items then
        region "Update" then
            self.total += rules.points(item)
            continue
        endregion
    end
    return self.total
end
endregion
region "Runtime" then
example := state()
endregion
fn endregion(region : int = 1) -> int
    return example.next(region)
end
switch endregion()
case 2 then
    region "Output" then
        print(example.total, endregion(region = 2))
    endregion
end
free(example)
"""
    (temporary / "rules.bl").write_text(
        'region "Rules" then\nexport fn points(value : int) -> int return value * 2 end\nendregion\n',
        encoding="utf-8")
    method.write_text(source, encoding="utf-8")
    command(EMITTER, method, alternate)
    with_regions = alternate.read_bytes()
    assert command(BLIT, "--no-jit", method).stdout.splitlines() == [b"12 16"]
    assert command(BLIT, "--jit", method).stdout.splitlines() == [b"12 16"]
    assert command(PLAYER, "--bytecode", alternate).stdout.splitlines() == [b"12 16"]
    # Keep source offsets and line mappings identical while removing the syntax.
    ungrouped = "".join(" " * (len(line) - 1) + "\n"
                        if line.lstrip().startswith(('region "', "endregion")) else line
                        for line in source.splitlines(keepends=True))
    method.write_text(ungrouped, encoding="utf-8")
    (temporary / "rules.bl").write_text(" " * len('region "Rules" then') + "\n"
                                        "export fn points(value : int) -> int return value * 2 end\n"
                                        + " " * len("endregion") + "\n", encoding="utf-8")
    command(EMITTER, method, alternate)
    assert alternate.read_bytes() == with_regions

    # A file-level region cannot close inside a function. A binary
    # operator also distinguishes an identifier from a closing marker.
    method.write_text("""region "helpers" then
fn base(endregion : int) -> int
    return
        endregion
end
fn add(endregion : int) -> int
    region "math" then
        return
            endregion + 1
    endregion
end
fn done()
    region "finish" then
        return
    endregion
end
endregion
done()
print(add(base(41)))
""", encoding="utf-8")
    command(EMITTER, method, alternate)
    assert command(BLIT, "--no-jit", method).stdout.splitlines() == [b"42"]
    assert command(BLIT, "--jit", method).stdout.splitlines() == [b"42"]
    assert command(PLAYER, "--bytecode", alternate).stdout.splitlines() == [b"42"]

    # A saved receiver in deferred or awaited startup needs the new table.
    # Plain indexed calls and calls without a temporary receiver stay portable.
    startup = temporary / "startup.bl"
    (temporary / "room.bl").write_text("fn enter(data : dict)\n    print(data.n)\n    free(data)\nend\n")
    for prefix, value, table in (
        ("", "[{ n := 7 }][0]", 58),
        ("defer ", "{ n := 7 }", None),
        ("await ", "named[0]", None),
        ("defer ", "[{ n := 7 }][0]", 59),
        ("await ", "[[{ n := 7 }]][0][0]", 59),
    ):
        startup.write_text(f"""import scene
named := [{{ n := 7 }}]
if true then
    {prefix}scene.add("room.bl", data = {value})
end
scene.flush()
scene.clear()
free(named)
""", encoding="utf-8")
        command(EMITTER, startup, alternate, "room.bl")
        compiled = bytearray(alternate.read_bytes())
        count = struct.unpack_from("<I", compiled, 16)[0]
        assert (count == table if table else count < 58), (prefix, count)
        played = command(PLAYER, "--bytecode", alternate)
        assert played.stdout.splitlines() == [b"7"] and not played.stderr, played
        if table == 59:
            struct.pack_into("<I", compiled, 16, 58)
            alternate.write_bytes(check_crc(compiled))
            rejected = command(PLAYER, "--diagnostics=json", "--bytecode", alternate, status=1)
            assert json.loads(rejected.stderr)["code"] == "BL4002" and not rejected.stdout, rejected

    # Only statically identified calls supplying the extension need version 7.
    for call, expected_version in (
        ('scene.replace(current, "room.bl")', 4),
        ('xpack.add_scene(1, "room.bl", 2, false, true, false)', 4),
        ('scene.replace(current, "room.bl", data = 7)', 7),
        ('scene.replace(current, "room.bl", 2, true, true, false, 7)', 7),
        ('xpack.add_scene(1, "room.bl", data = 7)', 7),
        ('xpack.add_scene(1, "room.bl", 0, true, true, true, 7)', 7),
        ('action(current, "room.bl", data = 7)', 4),
    ):
        startup.write_text(f"""import scene
import xpack
fn visit(current : any, action : fn)
    {call}
end
print("compiled")
""", encoding="utf-8")
        command(EMITTER, startup, alternate)
        assert struct.unpack_from("<I", alternate.read_bytes(), 8)[0] == expected_version, call
        played = command(PLAYER, "--bytecode", alternate)
        assert played.stdout.splitlines() == [b"compiled"] and not played.stderr, played

    prior_count = 1010  # Earlier version 4 native table.
    # Historical tables before static geometry and subsequent drawing effects.
    for table_size, types in ((prior_count, 113), (1027, 113), (1101, 114), (1103, 114), (1104, 114),
                              (1105, 114), (1106, 114), (1108, 114), (1110, 114), (1111, 114), (1112, 114), (1113, 114),
                              (1122, 114)):
        prior_image = bytearray(raw)
        struct.pack_into("<I", prior_image, 12, table_size)
        struct.pack_into("<I", prior_image, 20, types)
        alternate.write_bytes(check_crc(prior_image))
        prior = command(PLAYER, "--virtual-time", "--bytecode", alternate)
        assert prior.stdout == baseline.stdout and not prior.stderr, prior

    for operation, previous, args in (
        ("with_alpha", 1122, "img, img"),
        ("next_step", 1113, "board, vec2.ZERO, vec2.ZERO"),
        ("grade", 1101, "img, rect(0, 0, 1, 1)"),
        ("glow", 1103, "img, rect(0, 0, 1, 1)"),
        ("light", 1105, "vec2(0, 0), 1"),
        ("normal", 1106, "img, vec2.ZERO"),
        ("sun", 1106, "45"),
        ("set_normals", 1108, "map, 1, img"),
        ("draw_normals", 1108, "map"),
        ("from_gid", 1110, "map, 1"),
        ("texture", 1112, "1, 1"),
        ("ripple", 1111, "img, rect(0, 0, 1, 1), vec2.ZERO, 1"),
        ("lightmap", 1104, "img, img, rect(0, 0, 1, 1)"),
    ):
        effect = temporary / f"{operation}.bl"
        module = "tilemap" if operation in ("set_normals", "draw_normals", "from_gid") else "blit"
        if operation == "texture":
            module = "noise"
        elif operation == "with_alpha":
            module = "image"
        elif operation == "next_step":
            module = "pathfinding"
        effect.write_text(f"import {module}\nfn probe(img : image, map : tilemap, board : path_grid) {module}.{operation}({args}) end\n",
                          encoding="utf-8")
        command(EMITTER, effect, alternate)
        new_effect = bytearray(alternate.read_bytes())
        struct.pack_into("<I", new_effect, 12, previous)
        alternate.write_bytes(check_crc(new_effect))
        result = command(PLAYER, "--diagnostics=json", "--bytecode", alternate, status=1)
        diagnostic = json.loads(result.stderr)
        assert diagnostic["code"] == "BL4002" and "identifier is unavailable" in diagnostic["message"], result

    new_native = temporary / "static_length.bl"
    new_native.write_text("assert(vec2.length(vec2(3, 4)) == 5)\n", encoding="utf-8")
    command(EMITTER, new_native, alternate)
    newest = bytearray(alternate.read_bytes())
    struct.pack_into("<I", newest, 12, prior_count)
    struct.pack_into("<I", newest, 20, 113)
    alternate.write_bytes(check_crc(newest))
    result = command(PLAYER, "--diagnostics=json", "--bytecode", alternate, status=1)
    diagnostic = json.loads(result.stderr)
    assert diagnostic["code"] == "BL4002" and "identifier is unavailable" in diagnostic["message"], result

    for filename in ("foundation", "closures", "coroutines", "packed_records", "signals", "binary",
                     "convert", "switch", "defaults", "factories", "value_display", "easing", "tween", "temporary_collections", "pathfinding",
                     "particles", "compression", "noise", "tilemap_edit", "game_values", "reverse_iteration"):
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

    scene_source = temporary / "scene-source"
    scene_source.mkdir()
    scene_entry = scene_source / "main.bl"
    shutil.copyfile(PROJECT / "tests/scripts/scene_startup.bl", scene_entry)
    shutil.copytree(PROJECT / "tests/scripts/scenes", scene_source / "scenes")
    scene_paths = tuple(f"scenes/{name}.bl" for name in (
        "startup_array", "startup_callbacks", "startup_dict", "startup_default", "startup_init_failure", "startup_nested", "worker",
    ))
    command(EMITTER, scene_entry, alternate, *scene_paths)
    inspection = temporary / "inspection.blbc"
    shutil.copyfile(PROJECT / "tests/scripts/scene_inspection.bl", scene_entry)
    command(EMITTER, scene_entry, inspection, "scenes/inspect.bl", "scenes/startup_default.bl")
    previous_count, = struct.unpack_from("<I", raw, 12)
    inspection_count, = struct.unpack_from("<I", inspection.read_bytes(), 12)
    assert inspection_count == previous_count + 2
    shutil.rmtree(scene_source)
    inspected = command(PLAYER, "--virtual-time", "--bytecode", inspection)
    assert inspected.stdout.splitlines() == [b"scene inspection verified"] and not inspected.stderr, inspected
    stale = bytearray(inspection.read_bytes())
    struct.pack_into("<I", stale, 12, previous_count)
    inspection.write_bytes(check_crc(stale))
    rejected = command(PLAYER, "--diagnostics=json", "--bytecode", inspection, status=1)
    assert json.loads(rejected.stderr)["code"] == "BL4002" and not rejected.stdout, rejected
    played = command(PLAYER, "--virtual-time", "--bytecode", alternate)
    assert played.stdout.splitlines() == [b"scene startup data and cleanup verified"] and not played.stderr, played

    prior_render_source = temporary / "prior_canvas.bl"
    prior_render_source.write_text("import canvas\nsurface := canvas.create(8, 8)\nfree(surface)\n", encoding="utf-8")
    command(EMITTER, prior_render_source, alternate)
    prior_render = bytearray(alternate.read_bytes())
    struct.pack_into("<I", prior_render, 12, 1075)
    struct.pack_into("<I", prior_render, 20, 113)
    alternate.write_bytes(check_crc(prior_render))
    result = command(PLAYER, "--diagnostics=json", "--bytecode", alternate, status=1)
    diagnostic = json.loads(result.stderr)
    assert diagnostic["code"] == "BL4002" and "earlier rendering signatures" in diagnostic["message"], result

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
        assert diagnostic["message"].count(corrupt.name) == 1, diagnostic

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
