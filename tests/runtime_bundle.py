import json
import os
from pathlib import Path
import plistlib
import re
import struct
import subprocess
import sys
import tempfile
import zlib

from publish_support import executable


BLIT = Path(sys.argv[1]).resolve()
BUILD = Path(sys.argv[2]).resolve()
TARGET, VERSION = sys.argv[3:5]
WINDOWS = TARGET.startswith("windows-")
MACOS = TARGET == "macos-universal"


def command(*args, cwd, env=None, status=0):
    run = subprocess.run(args, cwd=cwd, env=env, capture_output=True, timeout=15)
    assert run.returncode == status, run
    return run


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def windows_resources(binary, expected_subsystem):
    data = binary.read_bytes()
    pe = struct.unpack_from("<I", data, 60)[0]
    optional = pe + 24
    assert struct.unpack_from("<H", data, optional + 68)[0] == expected_subsystem
    rva, size = struct.unpack_from("<II", data, optional + 112 + 2 * 8)
    sections, = struct.unpack_from("<H", data, pe + 6)
    headers, = struct.unpack_from("<H", data, pe + 20)
    first = optional + headers
    for at in range(first, first + sections * 40, 40):
        _, address, raw_size, raw = struct.unpack_from("<IIII", data, at + 8)
        if address == rva:
            assert 0 < size <= raw_size
            assert struct.unpack_from("<H", data, raw + 14)[0] == 4
            children = [struct.unpack_from("<I", data, raw + 16 + i * 8)[0] for i in range(4)]
            assert children == [3, 14, 16, 24]
            assert "Blit & Pack".encode("utf-16le") in data[raw:raw + size]
            assert b"\x89PNG\r\n\x1a\n" in data[raw:raw + size]
            return
    raise AssertionError("PE resources are absent")


def replace_macos_platform(binary):
    data = bytearray(binary)
    magic, = struct.unpack_from(">I", data)
    assert magic in (0xCAFEBABE, 0xCAFEBABF)
    first_slice, = struct.unpack_from(">Q" if magic == 0xCAFEBABF else ">I", data, 16)
    commands, = struct.unpack_from("<I", data, first_slice + 16)
    at = first_slice + 32
    changed = False
    for _ in range(commands):
        kind, size = struct.unpack_from("<II", data, at)
        if kind == 0x32 and struct.unpack_from("<I", data, at + 8)[0] == 1:
            struct.pack_into("<I", data, at + 8, 7)
            changed = True
        elif kind == 0x24:
            struct.pack_into("<I", data, at, 0x25)
            changed = True
        at += size
    assert changed, "The first slice has no macOS platform declaration"
    return data


with tempfile.TemporaryDirectory(prefix="blit runtime target ") as temporary:
    area = Path(temporary)
    sdk, bundles, project = (area / leaf for leaf in ("sdk", "bundles", "project"))
    project.mkdir()
    command("cmake", "--install", BUILD, "--config", "Release", "--component", "runtime-target",
            "--prefix", sdk, cwd=area)
    tools = Path(__file__).resolve().parents[1] / "tools"
    notice = area / "transitive.txt"
    notice.write_text("Runtime Bundle License Test\n", encoding="utf-8")
    command(sys.executable, "-B", tools / "stage_runtime.py", "--sdk", sdk, "--output", bundles,
            "--target", TARGET, "--notices", notice, cwd=area)
    bundle = bundles / TARGET
    env = {**os.environ, "BLIT_RUNTIME_DIR": str(bundles)}
    (project / "main.bl").write_text('n := 20 assert(n + 22 == 42) print("runtime target verified")\n', encoding="utf-8")
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes((0, 60, 105, 156, 255)))) + chunk(b"IEND", b"")
    (project / "icon.png").write_bytes(png)
    config = {"name": "Blit & Pack", "id": "org.blit.runtime", "version": "2.3.4-beta.1",
              "icon": "icon.png", "author": "A & B", "windows": {"console": True}}
    publishing = project / "publish.json"
    publishing.write_text(json.dumps(config), encoding="utf-8")

    runtime = bundle / "runtime.json"
    metadata = runtime.read_bytes()
    runtime.write_text(json.dumps({"format": 1, "target": TARGET, "version": "0.0.0"}), encoding="utf-8")
    refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
    assert b"bundle version" in refused.stderr
    runtime.write_bytes(metadata)
    player = bundle / "bin" / ("blit-player.exe" if WINDOWS else "blit-player")
    previous = player.read_bytes()
    player.rename(area / "saved-player")
    refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
    assert player.name.encode() in refused.stderr and TARGET.encode() in refused.stderr
    (area / "saved-player").rename(player)
    player.write_bytes(b"Invalid executable format")
    refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
    assert b"different executable format" in refused.stderr
    if MACOS:
        player.write_bytes(replace_macos_platform(previous))
        refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
        assert b"different executable format, platform" in refused.stderr
    if WINDOWS or MACOS:
        # Keep the import name's size unchanged, including its terminator.
        # An SDK or host library outside the target cannot repair this bundle.
        if WINDOWS:
            # SDL can also contain a copy of a DLL name outside the import table.
            changed = re.sub(rb"(?i)kernel32[.]dll\x00", b"missingx.dll\0", previous)
        else:
            changed = previous.replace(b"/usr/lib/libSystem.B.dylib\0", b"@rpath/missing-libxx.dylib\0")
        assert changed != previous and len(changed) == len(previous)
        player.write_bytes(changed)
        refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
        assert (b"missingx.dll" if WINDOWS else b"missing-libxx.dylib") in refused.stderr, refused
    player.write_bytes(previous)

    if TARGET.startswith("linux-"):
        notice_file = bundle / "DEPENDENCIES.txt"
        notice_file.rename(area / "saved.txt")
        refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
        assert b"DEPENDENCIES.txt" in refused.stderr
        (area / "saved.txt").rename(notice_file)

    libraries = bundle / "lib"
    libraries.mkdir(exist_ok=True)
    bad_library = libraries / ("probe.dll" if WINDOWS else "libprobe.dylib" if MACOS else "libprobe.so.1")
    bad_library.write_bytes(b"This is not a shared library")
    refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
    assert f"shared library '{bad_library.name}'".encode() in refused.stderr
    assert not refused.stdout
    bad_library.write_bytes(previous)
    refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
    assert f"shared library '{bad_library.name}'".encode() in refused.stderr
    assert not refused.stdout
    bad_library.unlink()
    if not any(libraries.iterdir()):
        libraries.rmdir()

    assert not (project / "build").exists()
    # A matching runtime.json cannot upgrade an older player. On macOS,
    # independently remove the capability from each Universal slice.
    scene = project / "scene.bl"
    for level, feature, source in (
        (3, "scene inspection", 'import scene fn enter() inspect := scene.list free(inspect()) end'),
        (2, "string addition", 'fn enter() s := "game" s += " ready" print(s) end'),
    ):
        marker = f"Blit player runtime level {level} ({feature})".encode()
        offsets = [m.start() for m in re.finditer(re.escape(marker), previous)]
        assert len(offsets) == (2 if MACOS else 1), offsets
        scene.write_text(source, encoding="utf-8")
        for offset in offsets:
            player.write_bytes(previous[:offset] + b"X" + previous[offset + 1:])
            refused = command(BLIT, "build", "--target", TARGET, cwd=project, env=env, status=1)
            assert TARGET.encode() in refused.stderr and marker in refused.stderr, refused
            assert not refused.stdout and not (project / "build").exists()
    scene.unlink()
    # A numeric program still publishes with a level 1 player.
    command(BLIT, "build", "--target", TARGET, cwd=project, env=env)
    player.write_bytes(previous)
    (project / "scene").mkdir()
    for filename in ("game.bl", "game#menu.bl"):
        (project / "scene" / filename).write_text("fn enter() end", encoding="utf-8")
    (project / "main.bl").write_text("""import scene
game := scene.add("scene/game.bl")
scene.flush()
ids := scene.list()
defer free(ids)
assert(scene.get("scene/game.bl") == game and scene.get(ids[0]) == game)
for invalid in [ids[0], "scene/game#menu.bl"] then
    rejected := false
    try
        scene.add(invalid)
    catch message
        rejected = message == "scene.add: path cannot contain '#'. Use scene.get for instance identifiers"
    end
    assert(rejected and scene.count() == 1 and scene.get(ids[0]) == game)
end
assert(scene.remove(scene.get(ids[0])))
assert(scene.get("scene/game.bl") == nil and scene.get(ids[0]) == nil)
assert(scene.count() == 0)
scene.flush()
print("runtime target" + " verified")
""", encoding="utf-8")
    assert command(BLIT, "--virtual-time", "main.bl", cwd=project).stdout.splitlines() == [b"runtime target verified"]
    result = command(BLIT, "build", "--target", TARGET, cwd=project, env=env)
    artifact = Path(result.stdout.decode().strip())
    launch = command(executable(artifact), cwd=area)
    assert launch.stdout.decode().splitlines() == ["runtime target verified"]
    embedded_notices = command(executable(artifact), "--blit-notices", cwd=area)
    assert b"Runtime Bundle License Test" in embedded_notices.stdout
    assert json.loads(metadata)["version"] == VERSION

    if WINDOWS:
        windows_resources(artifact, 3)
        config["windows"]["console"] = False
        publishing.write_text(json.dumps(config), encoding="utf-8")
        gui = Path(command(BLIT, "build", "--target", TARGET, cwd=project, env=env).stdout.decode().strip())
        windows_resources(gui, 2)
        assert command(gui, cwd=area).stdout.decode().splitlines() == ["runtime target verified"]
    elif MACOS:
        contents = artifact / "Contents"
        config = plistlib.loads((contents / "Info.plist").read_bytes())
        assert config["CFBundleName"] == "Blit & Pack" and config["NSHumanReadableCopyright"] == "A & B"
        assert config["CFBundleVersion"] == "2.3.4" and config["BlitSemanticVersion"] == "2.3.4-beta.1"
        assert config["CFBundleIconFile"] == "AppIcon.icns"
        assert (contents / "Resources" / "AppIcon.icns").read_bytes().startswith(b"icns")
        assert (contents / "Resources" / "game.blpk").is_file()
    else:
        desktop = (artifact.parent / "org.blit.runtime.desktop").read_text(encoding="utf-8")
        assert "[Desktop Entry]" in desktop and "Exec=game-org.blit.runtime\n" in desktop
        assert "Icon=org.blit.runtime\n" in desktop and "X-Blit-Version=2.3.4-beta.1\n" in desktop
        icon_bytes = (artifact.parent / "org.blit.runtime.png").read_bytes()
        assert icon_bytes.startswith(b"\x89PNG\r\n\x1a\n")
        assert struct.unpack_from(">II", icon_bytes, 16) == (256, 256)

print(f"Installed {TARGET} runtime, package metadata, launch and notices verified")
