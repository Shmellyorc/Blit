import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile


FMT, BLIT, ROOT = (Path(arg).resolve() for arg in sys.argv[1:4])


def format_run(*args, data=None, status=0, cwd=None):
    result = subprocess.run([FMT, *args], input=data, capture_output=True, timeout=8, cwd=cwd)
    assert result.returncode == status, result
    return result


MESSY = r'''    // UTF-8 ζ and escaped \{ordinary} braces
import   math
fn foo( n:number )->number
if n>0 then
// inside
return -  n+2
else if   n == 0 then
return 0
else
return 1
end
end


items : array[number] = [
1,
2
]
print("ζ { foo(1) } {count(items)} \{text\}")
free ( items )
'''
EXPECTED = r'''// UTF-8 ζ and escaped \{ordinary} braces
import math
fn foo(n : number) -> number
    if n > 0 then
        // inside
        return -n + 2
    else if n == 0 then
        return 0
    else
        return 1
    end
end

items : array[number] = [
    1,
    2
]
print("ζ {foo(1)} {count(items)} \{text\}")
free(items)
'''.encode("utf-8")


with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    original = root / "source ζ.bl"
    original.write_bytes(MESSY.replace("\n", "\r\n").encode("utf-8"))
    formatted = root / "formatted.bl"
    assert format_run(original).stdout == EXPECTED
    assert format_run("-", data=original.read_bytes()).stdout == EXPECTED
    assert format_run("-", data=EXPECTED).stdout == EXPECTED
    assert format_run("-", data=b"\n \t\n").stdout == b""
    assert format_run("-", data=b"  // lone comment\r\n\r\n").stdout == b"// lone comment\n"
    font = b'import font as face\nface.create("atlas.png",chars=face.charset.ASCII,spacing=0)\n'
    assert format_run("-", data=font).stdout == (
        b'import font as face\nface.create("atlas.png", chars = face.charset.ASCII, spacing = 0)\n')
    selection = b"switch  value\ncase 0,1 then\n// zero or one\nprint(value)\nelse\nprint(2)\nend\n"
    formatted_selection = (b"switch value\n    case 0, 1 then\n        // zero or one\n"
                           b"        print(value)\n    else\n        print(2)\nend\n")
    assert format_run("-", data=selection).stdout == formatted_selection
    assert format_run("-", data=formatted_selection).stdout == formatted_selection
    nested = (ROOT / "tests/scripts/nested_control_flow.bl").read_bytes().replace(b"\r\n", b"\n")
    unindented = b"\r\n".join(line.lstrip() for line in nested.split(b"\n"))
    assert format_run("-", data=unindented).stdout == nested
    assert format_run("-", data=nested).stdout == nested
    reverse_loops = (
        b"for key, value in reverse scenes then\n    print(key, value)\nend\n"
        b"for value in reverse scenes then\n    print(value)\nend\n"
        b"for key in reverse scenes.keys() then\n    print(key)\nend\n"
        b"for value in reverse scenes.values() then\n    print(value)\nend\n"
        b"for index, value in reverse items then\n    print(index, value)\nend\n"
        b"for value in reverse -2 .. 4 step 2 then\n    print(value)\nend\n"
    )
    unindented = b"\r\n".join(line.lstrip() for line in reverse_loops.replace(b" .. ", b"..").split(b"\n"))
    assert format_run("-", data=unindented).stdout == reverse_loops
    assert format_run("-", data=reverse_loops).stdout == reverse_loops
    defaults = b"pos:vec2\nconst quota:number\nitems:array [byte]\n"
    assert format_run("-", data=defaults).stdout == b"pos : vec2\nconst quota : number\nitems : array[byte]\n"
    parameter_defaults = (b'fn bounds(origin:vec2=vec2.ZERO, size:vec2=vec2(32))->rect\n'
                          b'return rect(origin,size)\nend\n'
                          b'fn total(\n// collection to count\nitems:array[int]=[1,2],\n'
                          b'extra:int=count({value:=vec2(1+2)})\n)->int\nreturn count(items)+extra\nend\n'
                          b'print(bounds(),total())\n')
    formatted_parameters = (b'fn bounds(origin : vec2 = vec2.ZERO, size : vec2 = vec2(32)) -> rect\n'
                            b'    return rect(origin, size)\nend\n'
                            b'fn total(\n    // collection to count\n    items : array[int] = [1, 2],\n'
                            b'    extra : int = count({ value := vec2(1 + 2) })\n) -> int\n'
                            b'    return count(items) + extra\nend\nprint(bounds(), total())\n')
    assert format_run("-", data=parameter_defaults).stdout == formatted_parameters
    assert format_run("-", data=formatted_parameters).stdout == formatted_parameters
    for contents in (parameter_defaults, formatted_parameters):
        formatted.write_bytes(contents)
        run = subprocess.run([BLIT, formatted], capture_output=True, encoding="utf-8", check=True, timeout=8)
        assert run.stdout == "rect(0, 0, 32, 32) 3\n" and not run.stderr, run
    enum_calls = b'record:=dict{type:ores .ore_type}\nore:=convert(to=ores . ore_type,value="Dirt")\n'
    formatted_enum_calls = b'record := dict { type : ores.ore_type }\nore := convert(to = ores.ore_type, value = "Dirt")\n'
    assert format_run("-", data=enum_calls).stdout == formatted_enum_calls
    assert format_run("-", data=formatted_enum_calls).stdout == formatted_enum_calls
    enum_keys = b'map:dict[ores .ore_type,int]={\nores . ore_type . Copper:=10,\n}\n'
    formatted_enum_keys = b'map : dict[ores.ore_type, int] = {\n    ores.ore_type.Copper := 10,\n}\n'
    assert format_run("-", data=enum_keys).stdout == formatted_enum_keys
    assert format_run("-", data=formatted_enum_keys).stdout == formatted_enum_keys
    literal_keys = b'map:dict[number,int]={\n0:=1\n-1:=2\n(0+1.5):=3\n}\na:={"ore type":=1,true:=2,nil:=3}\n'
    formatted_literal_keys = (b'map : dict[number, int] = {\n    0 := 1\n    -1 := 2\n'
                              b'    (0 + 1.5) := 3\n}\na := { "ore type" := 1, true := 2, nil := 3 }\n')
    assert format_run("-", data=literal_keys).stdout == formatted_literal_keys
    assert format_run("-", data=formatted_literal_keys).stdout == formatted_literal_keys
    factory = b"fn model .create(x:number)->model\nreturn model{x=x}\nend\n"
    assert format_run("-", data=factory).stdout == b"fn model.create(x : number) -> model\n    return model { x = x }\nend\n"
    receivers = (b"export(unit:actor)fn update(delta:number)\nunit.tick()\nend\n"
                 b"assert(true) (unit:actor)fn tick()->void end\n"
                 b"callback:=fn (value:number)->number return value end\n")
    formatted_receivers = (b"export (unit : actor) fn update(delta : number)\n    unit.tick()\nend\n"
                           b"assert(true) (unit : actor) fn tick() -> void end\n"
                           b"callback := fn(value : number) -> number return value end\n")
    assert format_run("-", data=receivers).stdout == formatted_receivers
    assert format_run("-", data=formatted_receivers).stdout == formatted_receivers
    regions = (b'region "Player" then // header\n'
               b'    // inside the outer region\n'
               b'    fn move()\n'
               b'        region "Setup" then\n'
               b'            items := [1, 2]\n'
               b'        endregion\n\n'
               b'        region "Cleanup" then\n'
               b'            free(items)\n'
               b'        endregion\n'
               b'    end\n'
               b'    region "Empty" then endregion\n'
               b'endregion\n')
    unindented = b"\r\n".join(line.lstrip() for line in regions.split(b"\n"))
    assert format_run("-", data=unindented).stdout == regions
    assert format_run("-", data=regions).stdout == regions
    cr = b'fn demo()\rregion "done" then\rreturn\rendregion\rend\rdemo()\r'
    normalized = b'fn demo()\n    region "done" then\n        return\n    endregion\nend\ndemo()\n'
    assert format_run("-", data=cr).stdout == normalized
    assert format_run("-", data=normalized).stdout == normalized
    formatted.write_bytes(normalized)
    subprocess.run([BLIT, "--check", formatted], check=True, timeout=8)
    assert format_run("-", data=b"if true then else\rif false then end").stdout == (
        b"if true then else if false then end\n")
    comment = b"// comment\rstill a comment\n"
    assert format_run("-", data=comment).stdout == comment
    assert b"missing 'endregion'" in format_run("-", data=b'region "Incomplete" then\n', status=1).stderr

    settings_path = root / "window_settings.bl"
    settings = (ROOT / "tests/editors/fixtures/window_settings.bl").read_bytes().replace(b"\r\n", b"\n")
    unindented = b"\r\n".join(line.lstrip() for line in settings.split(b"\n"))
    assert format_run("-", data=unindented).stdout == settings
    assert format_run("-", data=settings).stdout == settings
    consumer = root / "use_window_settings.bl"
    consumer.write_text('''import "window_settings" as settings
window := settings.Window()
print(settings.window_title, settings.base_height, window.width, settings.height(),
    settings.viewport.x, settings.viewport.y, settings.window_difference())
free(window)
''', encoding="utf-8")
    for declarations in (unindented, settings):
        settings_path.write_bytes(declarations)
        executed = subprocess.run([BLIT, consumer], capture_output=True, check=True, timeout=8)
        assert executed.stdout.splitlines() == [b"Snake in a Box 720 1280 720 320.0 180.0 560"], executed
    consumer.write_text('import "window_settings" as settings\nprint(settings.internal_width)\n', encoding="utf-8")
    rejected = subprocess.run([BLIT, "--check", consumer], capture_output=True, timeout=8)
    assert rejected.returncode == 1 and b"module has no export 'internal_width'" in rejected.stderr, rejected

    assert b"needs formatting" in format_run("--check", original, status=1).stderr

    formatted.write_bytes(EXPECTED)
    format_run("--check", formatted)
    executed = [
        subprocess.run([BLIT, filename], capture_output=True, encoding="utf-8", check=True, timeout=8)
        for filename in (original, formatted)
    ]
    assert executed[0].stdout == executed[1].stdout == "ζ 1 2 {text}\n"
    assert not executed[0].stderr and not executed[1].stderr
    if os.name != "nt":
        original.chmod(0o640)
    format_run("--write", original, formatted)
    assert original.read_bytes() == EXPECTED
    if os.name != "nt":
        assert stat.S_IMODE(original.stat().st_mode) == 0o640
    version = original.stat().st_mtime_ns
    format_run("--write", original)
    assert original.stat().st_mtime_ns == version
    format_run("--check", original, formatted)

    invalid = root / "invalid.bl"
    invalid.write_bytes(b"fn broken(")
    assert b"BL1003" in format_run("--write", invalid, status=1).stderr
    assert invalid.read_bytes() == b"fn broken("
    assert not list(root.glob(".blit-write-*"))

source_files = sorted(
    file for subtree in ("examples", "tests/scripts") for file in (ROOT / subtree).rglob("*.bl")
)
assert source_files
with tempfile.TemporaryDirectory(prefix="blit formatter corpus ") as folder:
    root = Path(folder)
    for start in range(0, len(source_files), 32):
        batch = source_files[start:start + 32]
        copies = [f"{start + index}.bl" for index in range(len(batch))]
        for source, copy in zip(batch, copies):
            shutil.copyfile(source, root / copy)
        format_run("--write", *copies, cwd=root)
        formatted = [(root / copy).read_bytes() for copy in copies]
        format_run("--write", *copies, cwd=root)
        for source, copy, expected in zip(batch, copies, formatted):
            assert (root / copy).read_bytes() == expected, source

print(f"Formatting, execution equivalence and idempotence verified over {len(source_files)} project scripts")
