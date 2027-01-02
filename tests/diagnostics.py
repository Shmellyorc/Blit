import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


BINARY = Path(sys.argv[1]).resolve()


def run(entry, *args, json_format=True, status=1, env=None):
    flags = ["--diagnostics=json"] if json_format else []
    result = subprocess.run([BINARY, *flags, *args, entry], capture_output=True, encoding="utf-8",
                            timeout=8, env=env)
    assert result.returncode == status, result
    if not json_format:
        return result.stderr
    events = [json.loads(line) for line in result.stderr.splitlines()]
    assert events and all(item["version"] == 1 for item in events), result
    return result.stdout, events


def fixture(root, name, content):
    path = root / name
    path.write_bytes(content if isinstance(content, bytes) else content.encode("utf-8"))
    return path


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder).resolve()
    # The caught string and the uncaught diagnostic must identify the same
    # asset, including the virtual path for an archive member.
    for loader, name, reason in (
        ("image.load", "森.png", "invalid or unsupported PNG, JPEG, BMP, WebP, or SVG image"),
        ("font.create", "表.png", "invalid or unsupported PNG, JPEG, BMP, WebP, or SVG image"),
        ("font.load", "字.ttf", "invalid font face or missing Unicode character map"),
    ):
        fixture(root, name, b"broken")
        for packed in (False, True):
            setup = "import image\nimport font\nimport fs\nimport archive\n"
            asset = name
            if packed:
                setup += f"""pack := archive.create("bad.pack")
source := fs.open("{name}")
archive.add_file(pack, "{name}", source)
free(source)
archive.finish(pack)
mount := archive.mount(pack, "庭")
free(pack)
"""
                asset = "庭/" + name
            extra = ', "A"' if loader == "font.create" else ""
            call = f'free({loader}("{asset}"{extra}))'
            entry = fixture(root, "load.bl", setup + f"""try
    {call}
catch message
    print(message)
end
{call}
""")
            caught, [event] = run(entry)
            assert event["code"] == "BL5001" and event["nativeOperation"] == loader.split(".")[1], event
            assert event["location"]["start"]["line"] == setup.count("\n") + 6, event
            assert caught.strip() == event["message"], event
            assert event["message"].startswith(f"{loader} '") and event["message"].endswith(f"{asset}': {reason}"), event

    # Only path-based loaders gain context. Decode failures on byte arrays
    # and unsuccessful argument validation keep their previous messages.
    fixture(root, "坏.dat", "[!!")
    for loader, detail in (
        ("archive.open", ": invalid archive signature"),
        ("xpack.inspect", ": invalid archive signature"),
        ("xpack.mount", ": invalid archive signature"),
        ("binary.load", " at byte 0: invalid native save signature"),
        ("binary.load_checked", ": invalid checked binary file header"),
        ("input.load_bindings", ": JSON byte 1: expected a JSON value"),
        ("locale.load", ": JSON byte 1: expected a JSON value"),
    ):
        module, operation = loader.split(".")
        for packed in (False, True):
            setup = "import fs\nimport archive\n"
            if module != "archive":
                setup += f"import {module}\n"
            name = "坏.dat"
            if packed:
                name = ("灯🌱" * 24 + "/") * 4 + name
                setup += f"""pack := archive.create("content.pack")
source := fs.open("坏.dat")
archive.add_file(pack, "{name}", source)
free(source)
archive.finish(pack)
mount := archive.mount(pack, "庭")
free(pack)
"""
                name = "庭/" + name
            call = f'{loader}("{name}")'
            entry = fixture(root, "content.bl", setup + f"""try
    {call}
catch message
    print(message)
end
{call}
""")
            caught, [event] = run(entry)
            message = event["message"]
            assert event["code"] == "BL5001" and event["nativeOperation"] == operation, event
            assert caught.rstrip("\r\n") == message and message.count("坏.dat") == 1, event
            prefix = loader + " '"
            assert message.startswith(prefix) and message.endswith("/坏.dat'" + detail), event
            assert "\ufffd" not in message and len(message.encode()) < 512, event
            if packed:
                assert message.startswith(prefix + "...") and "content.pack" not in message, event

    entry = fixture(root, "decode.bl", 'import binary\nimport fs\nb := fs.read_bytes("坏.dat")\nbinary.decode(b)\n')
    _, [event] = run(entry)
    assert event["message"] == "binary.decode at byte 0: invalid native save signature", event

    if os.name != "nt":
        # Exercise dynamic scene compilation with a path longer than the VM message.
        child = ("林🌱" * 24 + "/") * 4 + "坏.bl"
        (root / child).parent.mkdir(parents=True)
        fixture(root, child, "n := )")
        entry = fixture(root, "dynamic.bl", f"""import scene
where := "{child}"
try
    scene.add(where)
catch message
    print(message)
end
scene.add(where)
""")
        caught, [event] = run(entry)
        assert event["code"] == "BL1003" and event["message"] == "expected expression, found ')'", event
        assert Path(event["location"]["file"]) == root / child
        assert event["location"]["start"]["column"] == 6
        assert caught.startswith("scene.add: ...") and "\ufffd" not in caught, event
        assert caught.strip().endswith("/坏.bl:1:6 [BL1003] expected expression, found ')'"), event

    # A failed staged program owns the source behind the original error.
    # Keep the call in the trace, even after unwinding and discarding the stage.
    (root / "scenes").mkdir()
    fixture(root, "empty.bl", "fn enter() end\n")
    room = fixture(root, "scenes/game.bl", "\n" * 32 + """fn enter()
    collision := [1]
    for index in collision then
        coll_loc := grid
    end
end
""")
    for operation, call in (("add", 'scene.add("scenes/game.bl")'),
                            ("replace", 'scene.replace(current, "scenes/game.bl")')):
        main = fixture(root, "main.bl", 'import scene\ncurrent := scene.add("empty.bl")\n' +
                       "\n" * 25 + "fn enter()\n    " + call + "\nend\n")
        _, [event] = run(main, "--debug-memory")
        assert event["code"] == "BL2002" and event["message"] == "use of undeclared variable 'grid'", event
        assert event["nativeOperation"] == operation and Path(event["location"]["file"]) == room
        start = event["location"]["start"]
        assert (start["line"], start["column"], event["location"]["end"]["column"]) == (36, 21, 25)
        caller = event["trace"][0]["location"]
        assert Path(caller["file"]) == main and caller["start"]["line"] == 29 and caller["start"]["column"] == 5
        plain = run(main, "--color=never", json_format=False)
        assert plain.startswith(f"{room.as_posix()}:36:21: error[BL2002]: use of undeclared variable 'grid'"), plain
        assert f"at enter ({main.as_posix()}:29:5)" in plain and "coll_loc := grid" in plain

    main = fixture(root, "main.bl", 'import scene\nscene.add("scenes/game.bl")\n')
    for body, code in (('v : int = "bad"', "BL2001"), ("print(unknown)", "BL2002"),
                       ("import math\nmath.abs()", "BL2002"),
                       ("fn outer() fn inner() print(lost) end inner() end", "BL2002"),
                       ("fn work(v : int = false) end", "BL2001"),
                       ('import "absent.bl"', "BL3001"), ("n := )", "BL1003")):
        origin = fixture(root, "scenes/child.bl", "\n" + body + "\n")
        fixture(root, "scenes/middle.bl", 'import "child.bl"\n')
        room.write_text('import "middle.bl"\n', encoding="utf-8")
        _, [direct] = run(origin, "--check")
        _, [indirect] = run(main)
        assert indirect["code"] == code, indirect
        for key in ("code", "message", "location", "related", "help"):
            assert indirect[key] == direct[key], (key, direct, indirect)
        assert indirect["nativeOperation"] == "add"
    room.write_text("fn enter(a, b) end\n", encoding="utf-8")
    _, [event] = run(main)
    assert Path(event["location"]["file"]) == room and event["code"] == "BL2002", event
    room.write_text('fn enter()\n    assert(false, "scene initialization")\nend\n', encoding="utf-8")
    main.write_text('import scene\nscene.add("scenes/game.bl")\nscene.flush()\n', encoding="utf-8")
    _, [event] = run(main)
    assert Path(event["location"]["file"]) == room and event["code"] == "BL5001", event
    assert event["location"]["start"]["line"] == 2 and event["message"] == "scene initialization"

    def tile_error(call, suffix, setup=""):
        source = "import tilemap\nimport fs\nimport archive\n" + setup
        entry = fixture(root, "map.bl", source + f"""try
    free({call})
catch message
    print(message)
end
free({call})
""")
        caught, [event] = run(entry)
        operation = call.partition("(")[0]
        assert event["code"] == "BL5001" and event["nativeOperation"] == operation.split(".")[1], event
        assert event["location"]["start"]["line"] == source.count("\n") + 6, event
        message = event["message"]
        assert caught.rstrip("\r\n") == message and message.startswith(operation + ": "), event
        assert message.endswith(suffix) and "\ufffd" not in message, event
        return message

    def map_file(name, data):
        fixture(root, name, json.dumps(data, ensure_ascii=False))

    tiled = dict(orientation="orthogonal", width=1, height=1, tilewidth=8, tileheight=8)
    map_file("街.tmj", dict(tiled, tilesets=[dict(firstgid=1, source="灯.tsj")]))
    map_file("灯.tsj", dict(tilewidth=-1))
    map_file("港.world", dict(type="world", maps=[dict(fileName="街.tmj", x=0, y=0, width=8, height=8)]))
    world = 'world := tilemap.load_world("港.world")\n'
    message = tile_error("tilemap.load_level(world, 0)", "/灯.tsj: invalid Tiled tileset dimensions or offset", world)
    assert "街.tmj" not in message and "港.world" not in message, message
    map_file("街.tmj", dict(tiled, orientation="other"))
    tile_error("tilemap.world_level(world, 0)", "/街.tmj: Tiled world map orientation must be orthogonal or isometric", world)
    for data, reason in (
        (dict(data=[-1]), "Tiled global tile ID needs an unsigned 32-bit integer"),
        (dict(data="AA==", encoding="base64", compression="zlib"), "invalid or oversized Tiled zlib cell data"),
    ):
        map_file("街.tmj", dict(tiled, layers=[dict(type="tilelayer", name="Ground", **data)]))
        tile_error('tilemap.load("街.tmj")', "/街.tmj: " + reason)
    map_file("港.world", dict(type="world", patterns=[dict(regexp="[")]))
    tile_error('tilemap.load_world("港.world")', "/港.world: invalid Tiled world pattern at byte 1: missing terminating ] for character class")

    header = dict(identifier="Dock", pxWid=8, pxHei=8, externalRelPath="岸.ldtkl")
    level = dict(pxWid=8, pxHei=8, layerInstances=[])
    map_file("海.ldtk", dict(levels=[header]))
    map_file("岸.ldtkl", dict(level, pxWid=-1))
    tile_error('tilemap.load("海.ldtk")', "/岸.ldtkl: invalid LDtk level layers or pixel dimensions")
    map_file("岸.ldtkl", level)
    map_file("海.ldtk", dict(levels=[dict(header, bgColor="invalid")]))
    tile_error('tilemap.load("海.ldtk")', "/海.ldtk: invalid LDtk level background color")
    map_file("海.ldtk", dict(levels=[header, header]))
    tile_error('tilemap.load("海.ldtk", level = "Dock")',
               "tilemap.load: multiple LDtk levels share that identifier; select the level IID")

    # Exercise a long virtual path without requiring long host filesystem paths.
    member = ("灯🌱" * 24 + "/") * 4 + "岸.ldtkl"
    fixture(root, "broken.data", "[!!")
    setup = f"""pack := archive.create("maps.pack")
source := fs.open("broken.data")
archive.add_file(pack, "{member}", source)
free(source)
archive.finish(pack)
mount := archive.mount(pack, "庭")
free(pack)
"""
    for operation in ("load", "load_world"):
        message = tile_error(f'tilemap.{operation}("庭/{member}")', "/岸.ldtkl at byte 1: expected a JSON value", setup)
        assert message.startswith(f"tilemap.{operation}: ...") and len(message.encode()) < 512, message

    for source, actual in (
        ('s := "x" + 1', "number"),
        ('s := 2 + "x"', "number"),
        ('s := "x" s += false', "bool"),
        ('n := 1 n += "x"', "number"),
        ('s := "x" + nil', "nil"),
    ):
        entry = fixture(root, "concatenation.bl", source)
        _, [event] = run(entry, "--check")
        assert event["code"] == "BL2001" and event["message"] == f"expected string, got {actual}", event
        location = event["location"]
        assert location["start"]["byte"] == source.index("+"), event
        assert location["end"]["byte"] == source.index("+") + (2 if "+=" in source else 1), event

    for operator, statement in (("+", "print(s + value)"), ("+=", "s += value")):
        source = 'value : any = 1\ns := "x"\n' + statement
        entry = fixture(root, "concatenation.bl", source)
        _, [event] = run(entry)
        assert event["code"] == "BL5001" and event["message"] == "string concatenation requires two strings", event
        location = event["location"]
        assert location["start"]["byte"] == source.index(operator), event
        assert location["end"]["byte"] == source.index(operator) + len(operator), event

    for expression, code, message in (
        ("tween.value(alpha, 1, 1)", "BL2002", "use await tween.value"),
        ("await tween.value(limit, 0, 1)", "BL2002", "cannot animate a constant"),
        ("await tween.value(alpha + 1, 0, 1)", "BL2002", "writable variable"),
        ("await tween.value([alpha][0], 0, 1)", "BL2002", "tween.property"),
        ("await tween.value(label, 0, 1)", "BL2001", "number, vec2 or color"),
        ("await tween.value(alpha, vec2(0, 1), 1)", "BL2001", "expected number, got vec2"),
        ("await tween.value(to = 0, seconds = 1)", "BL2002", "missing argument 'target'"),
    ):
        entry = fixture(root, "fade.bl", 'import tween\nalpha := 0\nconst limit := 255\nlabel := "OK"\n' + expression)
        _, [event] = run(entry, "--check")
        assert event["code"] == code and message in event["message"], event
        assert event["location"]["start"]["line"] == 5, event

    entry = fixture(root, "types-ζ.bl", 'fn f()\r\n\tprint("😀") x : number = false\r\nend\r\n')
    _, [event] = run(entry, "--check", "--color=always")
    assert event["code"] == "BL2001" and event["severity"] == "error", event
    assert event["message"] == "expected number, got bool", event
    location = event["location"]
    assert Path(location["file"]) == entry, location
    start = location["start"]
    assert start == {"byte": entry.read_bytes().index(b"false"), "line": 2,
                     "column": 26, "utf16Column": 27}, location
    assert location["end"]["byte"] == start["byte"] + 5 and event["trace"] == [], event

    rendered = run(entry, "--check", "--color=always", json_format=False)
    assert "\x1b[1;31merror[BL2001]" in rendered and "^~~~~" in rendered, rendered
    assert '2 |     print("😀")' in rendered and "\r" not in rendered, rendered
    plain = run(entry, "--check", "--color=never", json_format=False)
    assert "\x1b" not in plain and "error[BL2001]" in plain, plain
    automatic = run(entry, "--check", "--color=auto", json_format=False,
                    env=dict(os.environ, NO_COLOR="1"))
    assert automatic == plain, automatic

    entry = fixture(root, "utf8.bl", b'print("\xff")\n')
    _, [event] = run(entry, "--check")
    assert event["code"] == "BL1001" and "UTF-8" in event["help"], event
    assert event["location"]["start"]["byte"] == 7, event
    entry = fixture(root, "syntax.bl", "fn invalid(\n")
    _, [event] = run(entry, "--check")
    assert event["code"] == "BL1003" and "expected" in event["message"], event

    for source, options, code, message in (
        ('for value in reverse "text" then end', ("--check",), "BL2001",
         "iteration requires a collection or number"),
        ("for key, value in reverse false then end", ("--check",), "BL2001",
         "two loop bindings require a collection"),
        ("for key, value in reverse 4 then end", ("--check",), "BL2001",
         "numeric ranges accept one loop binding"),
        ("for key, value in reverse [4][0] then end", ("--check",), "BL2001",
         "numeric ranges accept one loop binding"),
        ("for key, value in reverse 1..4 then end", ("--check",), "BL2001",
         "numeric ranges accept one loop binding"),
        ("for value in reverse [1] step 2 then end", ("--check",), "BL2001",
         "expected number, got array[number]"),
        ("for value in reverse 1..false then end", ("--check",), "BL2001",
         "expected number, got bool"),
        ("for value in reverse [true] then number_value : number = value end", ("--check",), "BL2001",
         "expected number, got bool"),
        ("for value in reverse 2.5 then end", (), "BL5001",
         "range bounds must be exact signed integers"),
        ("for value in reverse 0..2.5 then end", (), "BL5001",
         "range bounds must be exact signed integers"),
        ("for value in reverse 0..2 step 0 then end", (), "BL5001",
         "range step must be a positive signed integer"),
        ("for value in reverse 0..2 step 1.5 then end", (), "BL5001",
         "range step must be a positive signed integer"),
        ("count_value : any = 2.5\nfor value in reverse count_value then end", (), "BL5001",
         "range bounds must be exact signed integers"),
        ("count_value : any = 2\nfor key, value in reverse count_value then end", (), "BL5001",
         "two loop bindings require a collection"),
    ):
        entry = fixture(root, "reverse_iteration.bl", source + "\n")
        _, [event] = run(entry, *options)
        assert event["code"] == code and event["message"] == message, event
        assert event["location"]["start"]["line"] == source.count("\n") + 1, event

    unclosed = "if false then\nelse\n    if true then end\n"
    for text, line, message in (
        (unclosed, 4, "expected 'end', found 'end of file'"),
        (unclosed + "end\nend\n", 5, "expected 'end of file', found 'end'"),
        ("for i in 1 then\n    if true then\n    case 1 then\nend\nend\n", 3, "expected 'end', found 'case'"),
    ):
        entry = fixture(root, "unbalanced.bl", text)
        _, [event] = run(entry, "--check")
        assert event["code"] == "BL1003" and event["message"] == message, event
        assert event["location"]["start"]["line"] == line, event

    receiver = "export (self : heart_data) fn update(delta : number)"
    for text, code, line, message in (
        (receiver + " ->\nend\n", "BL2001", 3, "expected a return type"),
        (receiver + " -> number\n    return false\nend\n", "BL2001", 3, "expected number, got bool"),
        (receiver + " -> number\n    return\nend\n", "BL2001", 3, "return requires a number value"),
        (receiver + "\n", "BL1003", 3, "expected 'end', found 'end of file'"),
        (receiver + "\n    return\n", "BL1003", 4, "expected 'end', found 'end of file'"),
        (receiver + "\nend\nend\n", "BL1003", 4, "expected 'end of file', found 'end'"),
        ("fn outer()\n    (self : heart_data) fn update(delta : number)\n    end\nend\n",
         "BL2002", 3, "receiver methods require module scope"),
    ):
        entry = fixture(root, "receiver_result.bl", "export heart_data := dict { health : number }\n" + text)
        _, [event] = run(entry, "--check")
        assert event["code"] == code and event["message"] == message, event
        assert event["location"]["start"]["line"] == line, event

    def mixed_nesting(depth):
        openers = ("if false then\nelse\n", "switch 1\ncase 1 then\n",
                   "for i in 1 then\n", "defer then\n")
        body = "".join(openers[i % len(openers)] for i in range(depth))
        return ("reached := 0\nfn nested() -> void\n" + body + "reached += 1\n" + "end\n" * depth +
                "end\nnested()\nassert(reached == 1)\n")

    # The module and function body occupy two levels of the 128-block limit.
    entry = fixture(root, "deep.bl", mixed_nesting(126))
    result = subprocess.run([BINARY, "--no-jit", entry], capture_output=True, timeout=8)
    assert result.returncode == 0 and not result.stdout and not result.stderr, result
    for depth in (127, 1024):
        entry = fixture(root, "too_deep.bl", mixed_nesting(depth))
        _, [event] = run(entry, "--check")
        assert event["code"] == "BL1003" and event["message"] == "block nesting exceeds 128", event
    chain = "if false then " + "else if false then " * 512 + "else assert(true) end\n"
    entry = fixture(root, "flat_chain.bl", chain)
    result = subprocess.run([BINARY, "--no-jit", entry], capture_output=True, timeout=8)
    assert result.returncode == 0 and not result.stdout and not result.stderr, result

    entry = fixture(root, "imports.bl", 'import "/missing" as absent\n')
    _, [event] = run(entry, "--root", root, "--check")
    assert event["code"] == "BL3001" and event["help"], event

    for statement, code, reason in (
        ('import "../escape.bl"', "BL3001", "path resolves outside project root"),
        ('import "broken/"', "BL3001", "invalid import path"),
        ('import ./bad.bl', "BL1003", "invalid import syntax"),
        ('import folder/file.bl', "BL1003", "double quotes"),
        ('import "lib.bl" as', "BL1003", "identifier after 'as'"),
    ):
        entry = fixture(root, "imports.bl", "\n  " + statement + "\n")
        _, [event] = run(entry, "--check")
        assert event["code"] == code and reason in event["message"], event
        assert event["location"]["start"]["line"] == 2, event
        assert event["location"]["start"]["column"] == (19 if statement.endswith(" as") else 3), event

    if os.name == "posix" and os.geteuid() != 0:
        locked = fixture(root, "locked.bl", "")
        locked.chmod(0)
        try:
            entry = fixture(root, "imports.bl", 'import "./locked" as first\nimport "./locked" as second\n')
            _, events = run(entry, "--check", env=dict(os.environ, LC_ALL="C"))
            assert len(events) == 2
            for line, event in enumerate(events, 1):
                assert "cannot resolve import './locked': Permission denied" in event["message"], event
                assert event["location"]["start"]["line"] == line
        finally:
            locked.chmod(0o600)

    signature = "fn select(a : int, b : int = a + 1) -> int return b end\n"
    for statement, options, code, message, line in (
        ("fn f(a = 1, b) end", ("--check",), "BL1001", "required parameter 'b'", 1),
        ("fn f(a : bool = 1) end", ("--check",), "BL2001", "expected bool", 1),
        ("fn f(a : byte = 256) end", ("--check",), "BL2001", "cannot store", 1),
        ("fn f(a = a) end", ("--check",), "BL2002", "parameter 'a' is not initialized", 1),
        ("later := 5\nfn f(a = later, later = 2) end", ("--check",), "BL2002",
         "parameter 'later' is not initialized", 2),
        ("fn f(a = fn() return b end, b = 2) end", ("--check",), "BL2002",
         "parameter 'b' is not initialized", 1),
        ("x := copy(deep = true)", ("--check",), "BL2002", "missing argument 'collection'", 1),
        ("x := vec2(y = 4)", ("--check",), "BL2002", "missing argument 'x'", 1),
        ("d := {}\nx := get(d, fallback = 1)", ("--check",), "BL2002", "missing argument 'index'", 2),
        ("import image\nx := image.create(height = 2, color = #ffff00)", ("--check",),
         "BL2002", "missing argument 'width'", 2),
        ("callback := copy\nx := callback(deep = true)", (), "BL5001", "missing argument 'collection'", 2),
        (signature + "select(b = 3)", ("--check",), "BL2002", "missing argument 'a'", 2),
        (signature + "select(1, 2, 3)", ("--check",), "BL2002", "wrong number of arguments", 2),
        (signature + "select(1, c = 3)", ("--check",), "BL2002", "unknown argument 'c'", 2),
        (signature + "select(1, a = 3)", ("--check",), "BL2002", "argument 'a' already supplied", 2),
        (signature + "select(1, false)", ("--check",), "BL2001", "expected int, got bool", 2),
        (signature + "callback := select\ncallback(b = 3)", (), "BL5001", "missing argument 'a'", 3),
        (signature + "callback := select\ncallback(1, c = 3)", (), "BL5001", "unknown argument 'c'", 3),
        (signature + "callback := select\ncallback(1, a = 3)", (), "BL5001", "argument 'a' already supplied", 3),
        (signature + "callback := select\ncallback(1, false)", (), "BL5001", "expected int, got bool", 3),
    ):
        entry = fixture(root, "parameter_default.bl", statement)
        _, [event] = run(entry, *options)
        assert event["code"] == code and message in event["message"] and event["location"]["start"]["line"] == line, event

    _, [event] = run(root / "missing.bl")
    assert event["code"] == "BL3001" and event["location"] is None, event
    entry = fixture(root, "warning.bl", 'create("array")\n')
    _, [event] = run(entry, "--check", status=0)
    assert event["code"] == "BL2003" and event["severity"] == "warning" and event["help"], event

    entry = fixture(root, "unused.bl", """import binary
import runtime
fn replay()
    checkpoint := binary.encode(31)
    encode := binary.encode
    for i in 10 then
        binary.encode(i)
        await binary.encode(value = i)
        defer binary.encode(i, compress = true)
        encode(i)
        await encode(i)
        defer encode(i)
        assert(binary.decode(encode(i)) == i)
    end
    assert(binary.decode(checkpoint) == 31)
    free(checkpoint)
end
replay()
stats := runtime.stats()
assert(stats.managed_allocations == 0 and stats.managed_bytes == 0)
free(stats)
""")
    for options in (("--check",), ("--debug-memory",)):
        _, events = run(entry, *options, status=0)
        assert [e["location"]["start"]["line"] for e in events] == [7, 8, 9], events
        for event in events:
            assert event["code"] == "BL2004" and event["severity"] == "warning", event
            assert "binary.encode" in event["message"] and "free" in event["help"], event
            assert event["location"]["start"]["column"] == 9, event

    entry = fixture(root, "discard_hsv.bl", """import runtime

counter := dict { calls : int = 0 }
(self : counter) fn to_hsv() -> counter
    self.calls += 1
    return self
end

fn unwind(callback : fn)
    defer callback()
    throw "stop"
end

fn exercise()
    paint := #00ffff80
    read := paint.to_hsv
    extract := color.to_hsv
    held := read()
    other := extract(paint)
    held.hue = 12
    seen := counter()
    script := seen.to_hsv
    signal tick
    signal sample(input : color)
    tick.connect(read)
    tick.connect(script)
    sample.connect(extract)
    for i in 32 then
        paint.to_hsv()
        color.to_hsv(paint)
        defer paint.to_hsv()
        read()
        extract(paint)
        tick.emit()
        sample.emit(paint)
        try
            unwind(read)
            assert(false)
        catch reason
            assert(reason == "stop")
        end
    end
    tick.disconnect(read)
    free(tick)
    free(sample)
    read = script
    read()
    assert(seen.calls == 33)
    assert(held.hue == 12 and other.hue == 180 and other.alpha == 128)
    free(seen)
    free(other)
    free(held)
end

runtime.measure()
exercise()
await color.RED.to_hsv()
s := runtime.stats()
print(s.allocations, s.releases, s.managed_allocations, s.managed_bytes)
free(s)
""")
    for options in (("--check",), ("--debug-memory",)):
        output, events = run(entry, *options, status=0)
        if "--debug-memory" in options:
            # Two stored results, three explicit owners, eight calls per
            # round and one awaited call. None of the calls may be skipped.
            assert output.strip() == "262 262 0 0", output
        starts = [event["location"]["start"] for event in events]
        assert sorted((s["line"], s["column"]) for s in starts) == [(29, 9), (30, 9), (31, 9), (57, 1)], events
        for event in events:
            assert event["code"] == "BL2004" and event["severity"] == "warning", event
            assert event["message"] == "unused color.to_hsv result. Blit releases the returned dictionary", event
            assert "free" in event["help"], event

    entry = fixture(root, "discard_enum.bl", """import runtime
import window as display

stage := enum { Ready = -3 Run = 5 Play = 5 Done = 9 }
fn fail()
    defer stage.names()
    defer display.filter.values()
    throw "unwind"
end
fn read()
    stage.values()
    display.filter.names()
end
fn exercise()
    first := stage.names()
    second := stage.names()
    items := stage.values()
    modes := display.filter.values()
    first[0] = "changed"
    signal tick
    tick.connect(read)
    for i in 32 then
        stage.names()
        stage.values()
        display.filter.names()
        display.filter.values()
        tick.emit()
        try
            fail()
        catch reason
            assert(reason == "unwind")
        end
    end
    free(tick)
    assert(first[0] == "changed" and second[0] == stage.Ready.name())
    assert(second[2] == "Play" and items[2] == stage.Run)
    assert(count(modes) > 0)
    free(modes)
    free(items)
    free(second)
    free(first)
end
runtime.measure()
exercise()
await stage.values()
s := runtime.stats()
print(s.allocations, s.releases, s.managed_allocations, s.managed_bytes)
free(s)
""")
    for options in (("--check",), ("--debug-memory",)):
        output, events = run(entry, *options, status=0)
        if "--debug-memory" in options:
            # Four stored lists, one signal, eight lists per round and one awaited list.
            assert output.strip() == "262 262 0 0", output
        expected = {6: "names", 7: "values", 11: "values", 12: "names", 23: "names",
                    24: "values", 25: "names", 26: "values", 45: "values"}
        for event in events:
            name = expected.pop(event["location"]["start"]["line"])
            assert event["code"] == "BL2004" and event["severity"] == "warning", event
            assert event["message"] == f"unused enum.{name} result. Blit releases the returned array", event
            assert "free" in event["help"] and "bytes" not in event["help"], event
        assert not expected, expected

    entry = fixture(root, "discard.bl", """import archive
import binary
import compress
import fs
import image
import steam
import tcp
fn test(handle : file, buffer : checked_binary, sprite : image, pack : archive, stream : socket_handle)
    binary.create(4)
    buffer.raw()
    buffer.read_bytes(0)
    compress.encode(binary.create(7))
    compress.decode(binary.create(7))
    fs.read_bytes("save.bin")
    archive.read(pack, "map")
    image.encode(sprite, image.format.PNG)
    image.pixels(sprite)
    steam.cloud_read("slot")
    fs.read(handle, 1)
    tcp.receive(stream)
    reader := fs.read_bytes
    reader("save.bin")
end
""")
    _, events = run(entry, "--check", status=0)
    names = ["binary.create", "checked_binary.raw", "checked_binary.read_bytes", "compress.encode",
             "compress.decode", "fs.read_bytes", "archive.read", "image.encode", "image.pixels", "steam.cloud_read"]
    assert len(events) == len(names), events
    for line, (name, event) in enumerate(zip(names, events), 9):
        assert event["code"] == "BL2004" and name in event["message"], event
        assert event["location"]["start"]["line"] == line, event

    for source, args, code, message in (
        ('import draw\ndraw.text("x", vec2(0, 0), wrap = 20)', ("--check",), "BL2002", "unknown argument 'wrap'"),
        ('import font\nfont.measure("x", true)', ("--check",), "BL2001", "expected vec2 or rect, got bool"),
        ('import font\nbounds : any = true\nfont.measure("x", bounds)', (), "BL5001", "expected vec2 or rect, got bool"),
        ('import draw\npoints : array[int] = [0, 1, 2]\ndraw.polygon(points, #ffffff)', ("--check",), "BL2001",
         "expected array[vec2], got array[int]"),
    ):
        entry = fixture(root, "drawing.bl", source)
        _, [event] = run(entry, *args)
        assert event["code"] == code and event["message"] == message, event

    for source, code, message in (
        ('bounds := rect.EMPTY\nbounds.left = 1', "BL2002", "read-only"),
        ('bounds := rect.EMPTY\nbounds.bottom += 1', "BL2002", "read-only"),
        ('vec2.UP = vec2(2)', "BL2001", "assignment requires"),
        ('color.RED.a = 128', "BL2001", "assignment requires"),
        ('rect.EMPTY = rect(1, 2, 3, 4)', "BL2001", "assignment requires"),
        ('import math\nmath.round(1, "two")', "BL2001", "expected number"),
        ('color(1, b = 2)', "BL2002", "RGB color requires a green channel"),
        ('color(1, 2, a = 3)', "BL2002", "grayscale color alpha was supplied twice"),
    ):
        entry = fixture(root, "stdlib_values.bl", source)
        _, [event] = run(entry, "--check")
        assert event["code"] == code and message in event["message"], event

    for text, code, line, message in (
        ('switch 1\ncase 1, 1.0 then print("duplicate")\nend', "BL2002", 2, "duplicate constant"),
        ('switch 1\ncase "1" then print("wrong type")\nend', "BL2001", 2, "case value has type string"),
        ('switch nil\ncase 1 then print("unsupported")\nend', "BL2001", 1, "switch requires"),
        ('switch 1\ncase 1 print("missing then")\nend', "BL1003", 2, "expected 'then'"),
        ('value : any = nil\nswitch value\ncase 1 then print("unsupported")\nend', "BL5001", 2, "switch requires"),
    ):
        entry = fixture(root, "selection.bl", text)
        _, [event] = run(entry)
        assert event["code"] == code and event["location"]["start"]["line"] == line, event
        assert message in event["message"], event

    for text, code, message in (
        ('texture : image', "BL2001", "image requires an explicit initializer"),
        ('handler : fn', "BL2001", "fn requires an explicit initializer"),
        ('mode := enum {}\nchoice : mode', "BL2001", "empty enum mode has no default member"),
        ('first := dict { member : second }\nsecond := dict { member : first }', "BL2002", "recursive implicit default"),
    ):
        entry = fixture(root, "default.bl", text)
        _, [event] = run(entry, "--check")
        assert event["code"] == code and message in event["message"], event

    for target in ("vec2", "array", "dict", "canvas", "any", "void", "color"):
        entry = fixture(root, "bad_target.bl", f"value := convert(1, {target})")
        _, [event] = run(entry, "--check")
        assert event["code"] == "BL2001" and event["location"]["start"]["column"] == 21, event
        assert event["location"]["end"]["column"] == 21 + len(target), event
        assert event["message"].startswith(f"unsupported convert target '{target}': expected bool"), event

    for source, message in (
        ("print(int)", "undeclared variable 'int'"),
        ("print(convert(1, intr))", "undeclared variable 'intr'"),
        ("int := 1\nprint(convert(1, int))", "expected string, got number"),
        ("print(convert(to = int, other = 1))", "unknown argument 'other'"),
    ):
        entry = fixture(root, "convert_binding.bl", source)
        _, [event] = run(entry, "--check")
        assert message in event["message"], event

    for source in ('int := "string"\nassert(convert(42, int) == "42")',
                   'int := enum { READY = 1 }\nassert(convert("READY", int) == int.READY)'):
        entry = fixture(root, "convert_shadow.bl", source)
        assert run(entry, status=0, json_format=False) == ""

    for expression, message in (
        ('"start"', "unknown member name"),
        ('"7"', "unknown member name"),
        ("0", "undeclared numeric value"),
        ("7 / 2", "expected a whole number in signed 64-bit range"),
        ("false", "expected a string or number"),
    ):
        entry = fixture(root, "enum_conversion.bl",
                        f'mode := enum {{ START = 7 }}\nvalue := convert({expression}, mode)')
        _, [event] = run(entry, "--check")
        assert event["code"] == "BL2001" and event["location"]["start"]["line"] == 2, event
        assert event["message"] == f"{message} for enum mode", event

    entry = fixture(root, "enum_conversion.bl", 'mode := enum {}\nvalue := convert(0, mode)')
    _, [event] = run(entry, "--check")
    assert event["message"] == "undeclared numeric value for enum mode", event

    fixture(root, "first.bl", 'export mode := enum { START = 7 }')
    fixture(root, "second.bl", 'export mode := enum { START = 7 }')
    entry = fixture(root, "enum_conversion.bl",
                    'import "./first" as first\nimport "./second" as second\n'
                    'fn accept(value : first.mode) end\naccept(convert("START", second.mode))')
    _, [event] = run(entry, "--check")
    assert event["code"] == "BL2001" and event["location"]["start"]["line"] == 4, event

    assert event["message"] == "expected first.mode, got second.mode", event

    for expected, expression, actual in (
        ("east.mode", "items[0]", "west.mode"),
        ("array[east.mode]", "items", "array[west.mode]"),
        ("array[array[east.mode]]", "pages", "array[array[west.mode]]"),
        ("mode", "items[0]", "west.mode"),
    ):
        entry = fixture(root, "enum_origins.bl",
                        'import "./first" as west\nimport "./second" as east\n'
                        'mode := enum { START = 7 }\nitems := west.mode.values()\npages := [items]\n'
                        f'choice : {expected} = {expression}\n')
        _, [event] = run(entry, "--check")
        assert event["code"] == "BL2001" and event["location"]["start"]["line"] == 6, event
        assert event["message"] == f"expected {expected}, got {actual}", event

    fixture(root, "bridge.bl",
            'import "./first" as api\nexport fn choices() -> array[api.mode]\n    return api.mode.values()\nend\n')
    entry = fixture(root, "indirect.bl",
                    'import "./bridge" as bridge\nimport "./second" as east\n'
                    'items := bridge.choices()\nchoice : east.mode = items[0]\n')
    _, [event] = run(entry, "--check")
    assert event["message"] == "expected east.mode, got mode (from first.bl)", event

    for text, code, message in (
        ('mode := enum { OFF }\nfn mode.create() end', "BL2002", "requires a named dictionary"),
        ('model := dict {}\nfn outer() fn model.create() end end', "BL2002", "require module scope"),
        ('model := dict {}\nexport fn model.create() end', "BL2002", "export the named dictionary"),
        ('model := dict {}\nfn model.create() end\nfn model.create() end', "BL2002", "duplicate factory"),
        ('model := dict {}\nmodel.missing()', "BL2002", "no visible factory"),
        ('model := dict {}\nfn model.create() end\nvalue : model\nvalue.create()', "BL2002", "unknown named dictionary field"),
        ('model := dict {}\nfn model.create(seed : number) end\nmodel.create("bad")', "BL2001", "expected number"),
    ):
        entry = fixture(root, "factories.bl", text)
        _, [event] = run(entry, "--check")
        assert event["code"] == code and message in event["message"], event

    fixture(root, "private_factory.bl", 'export model := dict {}\nfn model.create() end\n')
    entry = fixture(root, "factory_import.bl", 'import "./private_factory.bl" as library\nlibrary.model.create()\n')
    _, [event] = run(entry, "--check")
    assert event["code"] == "BL2002" and "no visible factory" in event["message"], event

    for lookup, message in (
        ('get([1], -1, 0)', 'array index must be a nonnegative exact integer'),
        ('get("text", 0.5, "")', 'string index must be a nonnegative exact integer'),
        ('get(data, true, 0)', 'key does not satisfy the dictionary key type'),
        ('get(row, "missing")', "unknown named dictionary field 'missing'"),
        ('print(row["missing"])', "unknown named dictionary field 'missing'"),
        ('set(row, "missing", 0)', 'cannot change the fields of a named dictionary'),
        ('add(data, "key", 0)', 'key does not satisfy the dictionary key type'),
        ('add([1], 5, index = 2)', 'array index out of bounds'),
        ('add([1], 5, false, 0)', 'array insertion requires a named index argument'),
    ):
        entry = fixture(root, "lookup.bl", f'''model := dict {{ present := 1 }}
fn examine()
    row := model()
    data : dict[int, number] = {{}}
    assert(get(row, "missing", 42) == 42)
    {lookup}
end
examine()
''')
        _, [event] = run(entry)
        assert event["code"] == "BL5001" and event["message"] == message, event

    entry = fixture(root, "stale_lookup.bl", '''fn examine()
    owner := [1]
    items := []
    add(items, owner, false)
    free(owner)
    print(get(items, 0, 42))
end
examine()
''')
    _, [event] = run(entry)
    assert event["code"] == "BL5001" and event["message"] == \
        "collection reference refers to a freed allocation", event

    entry = fixture(root, "async.bl", '''import time
fn crash()
    assert(false, "bad \\"ζ\\"")
end
fn task()
    await time.frame
    crash()
end
fn start()
    task()
end
start()
print("started")
''')
    stdout, [event] = run(entry, "--virtual-time")
    assert stdout == "started\n", stdout
    assert event["code"] == "BL5001" and event["message"] == 'bad "ζ"', event
    assert event["nativeOperation"] == "assert", event
    assert [(frame["function"], frame["asyncOrigin"]) for frame in event["trace"]] == [
        ("crash", False), ("task", False), ("start", True), ("<module>", True)], event
    assert event["trace"][0]["location"] == event["location"], event
    rendered = run(entry, "--virtual-time", "--color=never", json_format=False)
    assert "at crash" in rendered and "asynchronous origin:" in rendered, rendered

    entry = fixture(root, "owners.bl", """owner := []
alias := owner
free(owner)
replacement := []
count(alias)
""")
    _, [event] = run(entry, "--debug-memory")
    assert [item["location"]["start"]["line"] for item in event["related"]] == [1, 3], event
    assert [item["message"] for item in event["related"]] == [
        "allocation created here", "allocation freed here"], event
    assert event["code"] == "BL5001" and event["help"], event
    _, [event] = run(entry)
    assert not event["related"], event

    entry = fixture(root, "shutdown.bl", """resource := []
fn exit()
    defer print("exit defer")
end
""")
    stdout, [leak] = run(entry, status=0)
    assert stdout == "exit defer\n", stdout
    assert leak["code"] == "BL5002" and leak["severity"] == "warning", leak
    assert leak["location"]["start"]["line"] == 1, leak

print("Compile, runtime, coroutine and ownership diagnostics verified")
