import json
import os
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys
import wave
import zlib

from publish_support import executable, install, temporary_output


BLIT = Path(sys.argv[1]).resolve()
ENV = {key: value for key, value in os.environ.items()
       if key not in ("BLIT_RUNTIME_DIR", "BLIT_PACKAGE_KEY")}
if "BLIT_TEST_RUNTIME_DIR" in ENV:
    ENV["BLIT_RUNTIME_DIR"] = ENV["BLIT_TEST_RUNTIME_DIR"]
KEY = "ab" * 32

ENTRY = r"""
// This comment belongs only to the source tree.
import archive
import audio
import font
import fs
import image
import path
import resource
import scene
import system
import time

assert(fs.read_text("assets/greeting.txt") == "packed greeting\n")
assert(not fs.exists("assets/draft.psd"))
assert(not fs.exists("assets/paint.aseprite"))
assert(not fs.exists("assets/cache.blc"))
assert(not fs.exists("assets/keep.md"))
assert(not fs.exists("outside.txt"))
assert(not fs.exists("main.bl"))
assert(not fs.exists("stages/layer.bl"))
assert(fs.read_text("assets/é.txt") == "accent")
base_retained := false
try
    archive.unmount(0)
catch problem
    base_retained = problem == "unknown archive mount id"
end
assert(base_retained)
read_only := false
try
    fs.write_text("assets/greeting.txt", "cannot replace archive content")
catch problem
    read_only = true
end
assert(read_only and fs.read_text("assets/greeting.txt") == "packed greeting\n")

stream := fs.open("assets/stream.bin")
fs.seek(stream, 65532)
block := fs.read(stream, 37)
assert(count(block) == 37)
for i in 0 .. count(block) then
    assert(block[i] == (65532 + i) % 251)
end
free(block)
fs.seek(stream, -13, origin = fs.origin.END)
assert(fs.tell(stream) == 209718)
tail := fs.read(stream)
assert(count(tail) == 13 and tail[12] == 209730 % 251)
free(tail)
free(stream)

sprite := image.load("assets/pixel.png")
assert(image.get_pixel(sprite, 0, 0) == #3c699cff)
pixels := font.create("assets/texture-font.png", " i.", spacing = 0)
assert(font.measure("i .", vec2(0, 0), pixels) == vec2(5, 3))
sheet := image.load("assets/texture-font.png")
copy := font.from_image(sheet, " i.", spacing = 1)
free(sheet)
assert(font.measure("i .", vec2(0, 0), copy, size = 2) == vec2(16, 6))
assert(font.charset.RAYLIB == font.charset.ASCII)
free(copy)
free(pixels)
paths := ["assets/pixel.png"]
batch := resource.preload(images = paths)
free(paths)
for attempt in 120 then
    progress := resource.info(batch)
    complete := progress.completed == progress.total
    free(progress)
    if complete then break end
    await time.frame()
end
preloaded := resource.take_preloaded(batch, 0)
assert(image.get_pixel(preloaded, 0, 0) == #3c699cff)
shared := resource.info(sprite)
assert(shared.backing_references == 2)
free(shared)
free(batch)
free(preloaded)
free(sprite)
audio.start(offline = true)
music := audio.stream("assets/music.wav")
assert(audio.length(music) == 2)
voice := audio.play(music)
audio.seek(voice, 1.5)
pcm := audio.render(10000)
assert(count(pcm) == 20000 and pcm[16000] > 0.49 and pcm[16000] < 0.51 and
       pcm[16001] > 0.49 and pcm[16001] < 0.51,
       "stream PCM length {count(pcm)} and channels {pcm[16000]}, {pcm[16001]}")
free(pcm)
audio.stop(voice)
free(music)

relative := path.join("stages", "layer.bl")
layer := scene.add(relative)
scene.flush()
assert(scene.alive(layer))
scene.update(0.25)
scene.clear()

arguments := system.arguments()
assert(count(arguments) == 2)
print("arguments", arguments[0], arguments[1])
free(arguments)
print("pack verified")
"""
SCENE = """
import fs
import "/support/state.bl" as state

fn enter()
    state.count += 1
end

fn update(delta : number)
    assert(state.count == 1 and delta == 0.25)
    print("compiled scene", fs.read_text("assets/é.txt"))
end
"""


def run(program, *args, cwd, env=ENV, status=0):
    result = subprocess.run([executable(program), *args], cwd=cwd, env=env, capture_output=True, timeout=15)
    assert result.returncode == status, result
    return result


def write_manifest(project, data):
    (project / "publish.json").write_text(json.dumps(data), encoding="utf-8")


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def game_path(result):
    return Path(result.stdout.decode().strip())


def pack_descriptor(artifact):
    if artifact.is_dir():
        return (artifact / "Contents" / "Resources" / "BlitGame").read_bytes()
    return artifact.read_bytes()[-32:]


with temporary_output(prefix="blit publish ") as temporary:
    area = Path(temporary).resolve(strict=True)
    project = area / "project"
    project.mkdir()
    for directory in ("assets", "stages", "support", "tests", ".git"):
        (project / directory).mkdir()
    (project / "main.bl").write_text(ENTRY, encoding="utf-8")
    (project / "stages/layer.bl").write_text(SCENE, encoding="utf-8")
    (project / "support/state.bl").write_text("export count := 0\n", encoding="utf-8")
    (project / "tests/broken.bl").write_text("not valid blit @", encoding="utf-8")
    (project / ".git/config").write_text("private data", encoding="utf-8")
    (project / "assets/greeting.txt").write_text("packed greeting\n", encoding="utf-8", newline="\n")
    (project / "assets/é.txt").write_text("accent", encoding="utf-8")
    (project / "assets/stream.bin").write_bytes((bytes(range(251)) * 836)[:209731])
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes((0, 60, 105, 156, 255)))) + chunk(b"IEND", b"")
    (project / "assets/pixel.png").write_bytes(png)
    def font_pixel(x, y):
        if y == 1 and 1 <= x <= 3:
            return bytes((0, 0, 0, 0))
        if y == 1 and x in (5, 7):
            return bytes((255, 255, 255, 255))
        return bytes((255, 0, 255, 255))

    font_png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 9, 3, 8, 6, 0, 0, 0))
    rows = b"".join(b"\0" + b"".join(font_pixel(x, y) for x in range(9)) for y in range(3))
    font_png += chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")
    (project / "assets/texture-font.png").write_bytes(font_png)
    with wave.open(str(project / "assets/music.wav"), "wb") as music:
        music.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
        music.writeframes(struct.pack("<h", 16384) * 96000)
    for name in ("assets/draft.psd", "assets/paint.aseprite", "assets/cache.blc", "assets/keep.md", "outside.txt"):
        (project / name).write_text("excluded", encoding="utf-8")
    if os.name != "nt":
        (project / "docs").mkdir()
        (project / "docs/local-reference").symlink_to("missing-notes.txt")
    manifest = {
        "name": "Game & Pack", "id": "org.blit.pack", "version": "1.0.1-beta.2+build.7",
        "icon": "assets/pixel.png", "windows": {"console": True},
        "assets": {"include": ["assets/**/greet?ng.txt", "assets/?.txt", "assets/*.bin", "assets/*.psd",
                               "assets/*.png", "assets/*.wav"],
                   "exclude": ["**/*.psd"]},
    }

    for edit, expected in (({"unknown": True}, b"unknown publishing field"),
                           ({"assets": {"include": ["../secret"]}}, b"relative glob"),
                           ({"output": "../outside"}, b"relative directory"),
                           ({"version": "01.0.0"}, b"semantic version"),
                           ({"package": {"compression": 0}}, b"wrong JSON type"),
                           ({"package": {"embedded": None}}, b"wrong JSON type"),
                           ({"targets": ["macos-universal", "macos-universal"]}, b"duplicate"),
                           ({"scripts": ["absent.bl"]}, b"absent.bl")):
        write_manifest(project, {**manifest, **edit})
        bad = run(BLIT, "build", cwd=project, status=1)
        assert expected in bad.stderr and not bad.stdout, bad
        assert not (project / "build").exists()
    (project / "publish.json").write_text('{"name":"Alpha","name":"Beta"}', encoding="utf-8")
    assert b"duplicate JSON" in run(BLIT, "build", cwd=project, status=1).stderr

    host_os = {"darwin": "macos", "win32": "windows", "linux": "linux"}[sys.platform]
    arch = "arm64" if platform.machine().lower() in {"arm64", "aarch64"} else "x64"
    host_target = "macos-universal" if host_os == "macos" else f"{host_os}-{arch}"

    write_manifest(project, {**manifest, "icon": "assets/missing.png"})
    bad = run(BLIT, "build", cwd=project, status=1)
    assert b"assets/missing.png" in bad.stderr and host_target.encode() in bad.stderr, bad
    assert not list((project / "build" / "release").glob(".*-staging"))
    write_manifest(project, manifest)
    embedded = game_path(run(BLIT, "build", cwd=project))
    assert embedded.parent == project / "build" / "release" / host_target, embedded
    original_player = executable(embedded).read_bytes()

    # An interrupted publish leaves the same reservation as an active build.
    staging = embedded.parent.with_name(f".{host_target}-staging")
    staging.mkdir()
    partial = staging / "partial"
    partial.write_bytes(b"work in progress")
    blocked = run(BLIT, "build", cwd=project, status=1)
    assert staging.name.encode() in blocked.stderr and b"interrupted build" in blocked.stderr, blocked
    assert partial.read_bytes() == b"work in progress"
    assert executable(embedded).read_bytes() == original_player
    staging.rename(area / "saved-staging")

    repeated = game_path(run(BLIT, "build", cwd=project))
    assert embedded == repeated and executable(repeated).read_bytes() == original_player
    previous = project / "build" / ".previous" / "release" / host_target / "1" / embedded.name
    assert executable(previous).read_bytes() == original_player
    assert not list(embedded.parent.glob("*.blpk"))
    assert pack_descriptor(embedded)[:8] == b"BLITGAME"
    assert b"This comment belongs only to the source tree" not in executable(embedded).read_bytes()
    assert str(project).encode() not in executable(embedded).read_bytes()
    embedded = install(embedded, area / "embedded")

    separate = {**manifest, "mode": "debug", "package": {"embedded": False, "compression": False}}
    write_manifest(project, separate)
    debug = game_path(run(BLIT, "build", "main.bl", cwd=project))
    assert debug.parent == project / "build" / "debug" / host_target
    external = install(debug, area / "external")
    sidecar = external.with_name(external.name + ".blpk")
    assert sidecar.stat().st_size > 209731
    assert b"BLITPACK" == sidecar.read_bytes()[:8]

    write_manifest(project, {**manifest, "package": {"encryption": True}})
    missing_build_key = run(BLIT, "build", cwd=project, status=1)
    assert b"BLIT_PACKAGE_KEY" in missing_build_key.stderr
    assert executable(repeated).read_bytes() == original_player
    assert not list(repeated.parent.parent.glob(".*-staging"))
    keyed = install(game_path(run(BLIT, "build", cwd=project, env={**ENV, "BLIT_PACKAGE_KEY": KEY})),
                    area / "encrypted")

    shutil.rmtree(project)
    assert not list(area.rglob("*.bl"))
    (embedded.parent / "assets").mkdir()
    (embedded.parent / "assets/greeting.txt").write_text("shadowed host data", encoding="utf-8")
    rename_suffix = ".exe" if os.name == "nt" else ".app" if embedded.is_dir() else ""
    renamed = embedded.with_name("renamed" + rename_suffix)
    embedded.rename(renamed)
    for artifact, env in ((renamed, ENV), (external, ENV), (keyed, {**ENV, "BLIT_PACKAGE_KEY": KEY})):
        result = run(artifact, "--", "Alpha", "café", cwd=area, env=env)
        assert result.stdout.decode().splitlines() == ["compiled scene accent", "arguments Alpha café", "pack verified"], result
        assert not result.stderr, result
        notices = run(artifact, "--blit-notices", cwd=area, env=env)
        assert b"Blit contributors" in notices.stdout and b"SDL" in notices.stdout and b"Monocypher" in notices.stdout
    assert (renamed.parent / "assets/greeting.txt").read_text() == "shadowed host data"
    assert b"BLIT_PACKAGE_KEY" in run(keyed, cwd=area, status=1).stderr
    assert b"authentication failed" in run(keyed, cwd=area, status=1,
                                          env={**ENV, "BLIT_PACKAGE_KEY": "ab" + "00" * 31}).stderr
    original = sidecar.read_bytes()
    sidecar.write_bytes(original[:-1])
    diagnostic = run(external, cwd=area, status=1).stderr
    assert b"size does not match" in diagnostic and diagnostic.count(sidecar.name.encode()) == 1, diagnostic
    sidecar.unlink()
    diagnostic = run(external, cwd=area, status=1).stderr
    assert b"missing game pack" in diagnostic and diagnostic.count(sidecar.name.encode()) == 1, diagnostic
    if external.is_dir():
        assert b"alongside the app (.app.blpk)" in diagnostic
        (renamed / "Contents/Resources/game.blpk").unlink()
        diagnostic = run(renamed, cwd=area, status=1).stderr
        assert b"missing game pack in the app resources (game.blpk)" in diagnostic

    singleton = area / "single"
    (singleton / "docs").mkdir(parents=True)
    (singleton / "assets/docs").mkdir(parents=True)
    (singleton / "docs/manual.md").write_text("Player manual", encoding="utf-8")
    (singleton / "docs/notes.md").write_text("Development notes", encoding="utf-8")
    (singleton / "docs/snippet.bl").write_text("not a complete Blit program @", encoding="utf-8")
    (singleton / "docs/guide_scene.bl").write_text('fn enter() print("guide scene") end\n', encoding="utf-8")
    (singleton / "assets/docs/hint.md").write_text("Hint", encoding="utf-8")
    for name in ("CMakeUserPresets.json", "game.sln", "game.VCXPROJ.USER", "SAMPLE.BL", "README.md"):
        (singleton / name).write_text("Development input", encoding="utf-8")
    for name in ("BLIT.PROJECT", "Publish.JSON", "XPACK.JSON", "cmakepresets.JSON"):
        (singleton / "assets" / name).write_text("Development input", encoding="utf-8")
    (singleton / "standalone.bl").write_text('''import fs
import scene
assert(fs.read_text("assets/docs/hint.md") == "Hint")
assert(not fs.exists("docs/notes.md") and not fs.exists("docs/snippet.bl"))
assert(not fs.exists("CMakeUserPresets.json") and not fs.exists("game.sln"))
assert(not fs.exists("game.VCXPROJ.USER") and not fs.exists("SAMPLE.BL"))
assert(not fs.exists("README.md"))
assert(not fs.exists("assets/BLIT.PROJECT") and not fs.exists("assets/Publish.JSON"))
assert(not fs.exists("assets/XPACK.JSON") and not fs.exists("assets/cmakepresets.JSON"))
if fs.exists("docs/manual.md") then
    assert(fs.read_text("docs/manual.md") == "Player manual")
    layer := scene.add("docs/guide_scene.bl")
    scene.flush()
    assert(scene.alive(layer))
    scene.clear()
end
print("single file")
''', encoding="utf-8")
    bare = game_path(run(BLIT, "build", singleton / "standalone.bl", cwd=area))
    assert run(bare, cwd=area).stdout.decode().splitlines() == ["single file"]
    write_manifest(singleton, {"entry": "standalone.bl", "scripts": ["docs/guide_scene.bl"],
                               "assets": {"include": ["**/manual.md", "assets/docs/**", "game.*"]}})
    with_manual = game_path(run(BLIT, "build", cwd=singleton))
    archived = singleton / "build" / ".previous" / "release" / host_target / "1" / bare.name
    assert run(archived, cwd=area).stdout.decode().splitlines() == ["single file"]
    assert run(with_manual, cwd=area).stdout.decode().splitlines() == ["guide scene", "single file"]

    profiles = area / "profiles"
    (profiles / "assets").mkdir(parents=True)
    (profiles / "editions").mkdir()
    for name in ("shared", "full", "hidden"):
        (profiles / "assets" / f"{name}.txt").write_text(name, encoding="utf-8")
    # Equal CRCs must still resolve to separate compressed chunks.
    tail = bytes(65536 - 8)
    collision_a = bytes.fromhex("9a47cbf6fabdd628") + tail
    collision_b = bytes.fromhex("03ce4de3fde87e06") + tail
    assert collision_a != collision_b and zlib.crc32(collision_a) == zlib.crc32(collision_b)
    (profiles / "assets/collision-a.bin").write_bytes(collision_a)
    (profiles / "assets/collision-b.bin").write_bytes(collision_b)
    other_os = "windows" if host_os != "windows" else "linux"
    feature_probe = f'''import fs
import system
tags := system.features()
assert(tags[0] == "{host_os}" and system.has_feature(tag = "{host_os}"))
assert(not system.has_feature("{other_os}") and not system.has_feature("DEMO"))
assert(not system.has_feature("missing"))
if system.has_feature("demo") then
    assert(count(tags) == 3 and tags[1] == "demo" and tags[2] == "store.steam")
else
    assert(count(tags) == 1)
    first := fs.read_bytes("assets/collision-a.bin")
    second := fs.read_bytes("assets/collision-b.bin")
    assert(count(first) == 65536 and first[0] == 154)
    assert(count(second) == 65536 and second[0] == 3)
    free(first)
    free(second)
end
tags[0] = "changed"
assert(system.has_feature("{host_os}") and not system.has_feature("changed"))
free(tags)
assert(fs.exists("assets/shared.txt"))
print(system.has_feature("demo"), fs.exists("assets/full.txt"), fs.exists("assets/hidden.txt"))
'''
    (profiles / "main.bl").write_text(feature_probe + 'print("main entry")\n', encoding="utf-8")
    (profiles / "editions/demo.bl").write_text(feature_probe + 'print("demo entry")\n', encoding="utf-8")
    base = {"id": "org.blit.profiles", "windows": {"console": True},
            "assets": {"include": ["assets/**"], "exclude": ["assets/hidden.txt"]}}
    demo_settings = {"target": host_target, "tags": ["demo", "store.steam", host_os, "demo"],
                     "entry": "editions/demo.bl", "mode": "debug",
                     "assets": {"include": ["assets/shared.txt", "assets/hidden.txt"]},
                     "package": {"embedded": False, "compression": False}}
    for name, bad_profile, expected in (("demo", {"tags": ["DEMO"]}, b"lowercase"),
                                        ("demo", {"tags": [other_os]}, b"different platform"),
                                        ("demo", {"target": "unknown"}, b"supported publishing target"),
                                        ("demo", {"id": "org.blit.other"}, b"unknown publishing field"),
                                        ("../demo", {}, b"profile names")):
        write_manifest(profiles, {**base, "targets": {name: {**demo_settings, **bad_profile}}})
        assert expected in run(BLIT, "build", cwd=profiles, status=1).stderr
    write_manifest(profiles, {**base, "targets": [host_target]})
    legacy_list = game_path(run(BLIT, "build", "--backend", "vm", cwd=profiles))
    assert legacy_list.parent == profiles / "build" / "release" / host_target
    write_manifest(profiles, {**base, "targets": {
        "full": {"target": host_target}, "other": {"target": host_target},
    }})
    conflict = run(BLIT, "build", "--backend", "vm", cwd=profiles, status=1)
    assert b"profiles share an output directory" in conflict.stderr and not conflict.stdout
    write_manifest(profiles, {**base, "targets": {"full": {"target": host_target}, "demo": demo_settings}})
    assert run(BLIT, "main.bl", cwd=profiles).stdout.decode().splitlines() == ["false true true", "main entry"]
    assert b"mutually exclusive" in run(BLIT, "build", "--target", host_target, "--profile", "demo",
                                        cwd=profiles, status=2).stderr
    assert b"profile not found" in run(BLIT, "build", "--profile", "missing", cwd=profiles, status=1).stderr
    both = run(BLIT, "build", "--backend", "vm", cwd=profiles).stdout.decode().splitlines()
    assert len(both) == 2 and both[0] != both[1]
    full, demo = map(Path, both)
    assert full == legacy_list
    assert demo.parent == profiles / "build" / "debug" / host_target
    assert not list(full.parent.glob("*.blpk")) and len(list(demo.parent.glob("*.blpk"))) == 1
    selected = game_path(run(BLIT, "build", "--profile", "demo", "--backend", "vm", cwd=profiles))
    assert selected == demo
    direct = game_path(run(BLIT, "build", "--target", host_target, "--backend", "vm", cwd=profiles))
    assert direct == full and not list(direct.parent.glob("*.blpk"))
    history = profiles / "build" / ".previous"
    replay = [(install(artifact, area / f"edition-{i}"), expected) for i, (artifact, expected) in enumerate([
        (history / "release" / host_target / "2" / full.name, ["false true false", "main entry"]),
        (history / "debug" / host_target / "1" / demo.name, ["true false false", "demo entry"]),
        (selected, ["true false false", "demo entry"]), (direct, ["false true false", "main entry"]),
        (history / "release" / host_target / "1" / legacy_list.name, ["false true false", "main entry"]),
    ])]
    shutil.rmtree(profiles)
    for artifact, expected in replay:
        result = run(artifact, cwd=area)
        assert result.stdout.decode().splitlines() == expected and not result.stderr, result

print("Embedded, separate and encrypted game packs ran without project source")
