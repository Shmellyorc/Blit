import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from publish_support import executable, install


BLIT = Path(sys.argv[1]).resolve()
ENV = {key: value for key, value in os.environ.items() if key not in ("BLIT_RUNTIME_DIR", "BLIT_PACKAGE_KEY")}
if "BLIT_TEST_RUNTIME_DIR" in ENV:
    ENV["BLIT_RUNTIME_DIR"] = ENV["BLIT_TEST_RUNTIME_DIR"]
SECRET = "ab" * 32

GAME = """
import archive
import fs
import scene
import text
import xpack

fn expect_failure(action : fn, expected : string)
    failed := false
    try
        action()
    catch message
        assert(message == expected, message)
        failed = true
    end
    assert(failed)
end

available := xpack.inspect("bonus.xpack")
assert(available.id == "org.blit.bonus" and available.game == "org.blit.game")
assert(available.mount == "addons/bonus" and available.mount_id == nil)
assert(available.has_scripts and not available.scripts_allowed)
assert(available.dependencies["org.blit.core"] == ">=1.1.0 <2.0.0")
assert(not fs.exists("addons/bonus/proof.txt"))
free(available)
snapshot := xpack.mounted()
assert(count(snapshot) == 0)
free(snapshot)

expect_failure(fn() xpack.mount("bonus.xpack") end, "mount the required XPack dependencies first")
expect_failure(fn() xpack.mount("wrong-game.xpack") end, "XPack targets a different game ID")
expect_failure(fn() xpack.mount("wrong-version.xpack") end, "XPack does not support this game version")
old := xpack.mount("old.xpack")
expect_failure(fn() xpack.mount("bonus.xpack") end, "mounted XPack dependency has an incompatible version")
xpack.unmount(old)

core := xpack.mount("core.xpack")
expect_failure(fn() xpack.mount("core.xpack") end, "an XPack with that ID is already mounted")
assert(fs.read_text("xpacks/org.blit.core/proof.txt") == "isolated")
assert(not fs.exists("proof.txt"))
assert(not fs.exists("xpacks/org.blit.core/docs/notes.md"))
opened := fs.open("xpacks/org.blit.core/proof.txt")
bonus := xpack.mount("bonus.xpack")
snapshot = xpack.mounted()
assert(count(snapshot) == 2)
assert(snapshot[0].mount_id == core and not snapshot[0].has_scripts)
assert(snapshot[1].mount_id == bonus and snapshot[1].has_scripts and not snapshot[1].scripts_allowed)
expect_failure(fn() xpack.unmount(core) end, "another mounted XPack requires this pack")
expect_failure(fn() archive.unmount(core) end, "use xpack.unmount to unmount an expansion pack")
expect_failure(fn() xpack.add_scene(bonus, "stage.bl") end, "XPack scripts require explicit permission at mount")
assert(fs.read_text("addons/bonus/proof.txt") == "bonus")
xpack.unmount(bonus)
assert(snapshot[1].id == "org.blit.bonus")
free(snapshot)
assert(not fs.exists("addons/bonus/proof.txt"))

assert(fs.read_text("assets/layer.txt") == "base")
expect_failure(fn() xpack.mount("overlay.xpack") end, "an XPack at the project root requires an explicit overlay")
overlay := xpack.mount("overlay.xpack", overlay = true)
assert(fs.read_text("assets/layer.txt") == "overlaid")
xpack.unmount(overlay)
assert(fs.read_text("assets/layer.txt") == "base")

key := array[byte](32)
expect_failure(fn() xpack.inspect("secret.xpack") end, "encrypted archive requires a 32-byte key")
expect_failure(fn() xpack.mount("secret.xpack") end, "encrypted archive requires a 32-byte key")
expect_failure(fn() xpack.mount("secret.xpack", key = key) end, "archive directory authentication failed")
for i in 32 then key[i] = 171 end
available = xpack.inspect("secret.xpack", key = key)
assert(available.id == "org.blit.secret" and not available.has_scripts)
free(available)
secret := xpack.mount("secret.xpack", key = key)
free(key)
assert(fs.read_text("xpacks/org.blit.secret/proof.txt") == "encrypted")
xpack.unmount(secret)

live : any = { packed := [55, 66] }
bonus = xpack.mount("bonus.xpack", allow_scripts = true)
second := xpack.mount("second.xpack", allow_scripts = true)
fn packed_startup(launch : fn, mount : int)
    stock := ["host"]
    alias := stock
    path := "supplies.bl"
    expect_failure(fn() xpack.add_scene(mount, path, data = [stock]) end,
                   "scene.add: enter expects dict startup data: incompatible value type")
    assert(alias[0] == "host")
    pending := xpack.add_scene(mount, path, data = { items := alias, same := stock })
    assert(scene.remove(pending))
    if true then
        defer launch(mount, path, 1, true, true, true, [{ items := alias, same := stock }][0])
    end
    await launch(mount, path, data = [[{ items := alias, same := stock }]][0][0])
    alias[0] = "changed"
    scene.flush()
    assert(stock[0] == "changed")
    free(stock)
    scene.clear()
    scene.flush()
end
await packed_startup(xpack.add_scene, bonus)
one := xpack.add_scene(bonus, "stage.bl")
two := xpack.add_scene(second, "stage.bl", layer = 2)
scene.flush()
assert(scene.alive(one) and scene.alive(two))
ids := scene.list()
assert(scene.count() == 4 and ids[0] != ids[3] and ids[1] != ids[2])
assert(text.starts_with(ids[1], "auxiliary.bl#") and text.starts_with(ids[2], "auxiliary.bl#"))
assert(text.starts_with(ids[0], "stage.bl#") and text.starts_with(ids[3], "stage.bl#"))
assert(scene.get(ids[0]) == one and scene.get(ids[3]) == two)
scene.update(0.25)
assert(live.packed[0] == 55 and live.packed[1] == 66)
free(live)

xpack.unmount(bonus)
assert(not fs.exists("addons/bonus/proof.txt"))
expect_failure(fn() xpack.add_scene(bonus, "stage.bl") end, "unknown XPack mount id")
scene.update(0.5)
scene.remove(one)
scene.remove(two)
scene.flush()
assert(scene.get(ids[0]) == nil and scene.get(ids[3]) == nil)
free(ids)
xpack.unmount(second)

again := xpack.mount("bonus.xpack")
expect_failure(fn() xpack.add_scene(again, "stage.bl") end, "XPack scripts require explicit permission at mount")
xpack.unmount(again)
again = xpack.mount("bonus.xpack", allow_scripts = true)
one = xpack.add_scene(again, "stage.bl")
scene.flush()
scene.update(1)
scene.clear()
xpack.unmount(again)
xpack.unmount(core)
assert(not fs.exists("xpacks/org.blit.core/proof.txt"))
bytes := fs.read(opened)
assert(count(bytes) == 8 and bytes[0] == 105 and bytes[7] == 100)
free(bytes)
free(opened)
print("xpacks verified")
"""

STAGE = """
import scene
import "/state.bl" as state

mode := enum { ENABLED, STANDBY, PAUSED, DISABLED = 5 }
particle := dict { position : int = 3, active := mode.ENABLED }
stats := { visits := 0 }

fn particle.create() -> particle
    assert(stats.visits == 0)
    return particle()
end

(unit : particle) fn advance(distance : int) -> int
    unit.position += distance
    return unit.position
end

fn counter(seed : number) -> fn
    return fn(amount : number) -> number
        seed += amount
        return seed
    end
end

fn enter()
    assert(state.bump(2) == 2)
    names := mode.names()
    members := mode.values()
    assert(names[0] == "ENABLED" and members[3] == mode.DISABLED and mode.contains("DISABLED"))
    assert(members[3].name() == "DISABLED")
    free(names)
    free(members)
    records : array[particle] = [particle.create()]
    assert(records[0].position == 3 and records[0].active == mode.ENABLED)
    assert(records[0].advance(2) == 5)
    dynamic : any = records[0]
    assert(dynamic.advance(3) == 8 and records[0].position == 8)
    assert("{records[0].active}" == "mode.ENABLED")
    switch records[0].active
        case mode.ENABLED then assert(true)
        case mode.STANDBY, mode.PAUSED, mode.DISABLED then assert(false)
        else assert(false)
    end
    free(records)
    callback := counter(10)
    assert(callback(8) == 18 and callback(2) == 20)
    scene.add("auxiliary.bl", visible = false)
end

fn update(delta : number)
    stats.visits += 1
    print(state.label(), stats.visits, delta)
end

fn exit()
    free(stats)
end
"""


def command(program, *args, cwd, env=ENV, status=0):
    result = subprocess.run([executable(program), *args], cwd=cwd, env=env, capture_output=True, timeout=15)
    assert result.returncode == status, result
    return result


def project_file(root, name, text):
    path = root / name
    path.parent.mkdir(exist_ok=True, parents=True)
    path.write_text(text, encoding="utf-8")


def manifest(root, filename, info):
    project_file(root, filename, json.dumps(info))


def pack(source_root, bundle_root, label, pack_id, content,
         *, version="1.2.0", game="org.blit.game", compatibility=">=2.0.0-rc.1 <3.0.0",
         mount=None, dependency=None, code=False, encrypted=False):
    source = source_root / label
    info = {"name": label, "id": pack_id, "version": version, "game": game, "game_version": compatibility}
    if mount is not None:
        info["mount"] = mount
    if dependency is not None:
        info["dependencies"] = dependency
    if encrypted:
        info["package"] = {"compression": False, "encryption": True}
    if code:
        info["entry"] = "supplies.bl" if label == "bonus" else "stage.bl"
        info["mode"] = "debug"
        project_file(source, "stage.bl", STAGE)
        project_file(source, "supplies.bl", """
fn enter(data : dict)
    assert(data.items[0] == "host")
    data.items[0] = "pack"
    assert(data.same[0] == "pack")
    print("supplies")
    free(data)
end
""")
        project_file(source, "state.bl", f"""
count := 0
export fn label() -> string return "{label}" end
export fn bump(amount : number) -> number
    count += amount
    return count
end
""")
        project_file(source, "auxiliary.bl", f'fn enter() print("aux {label}") end\n')
    manifest(source, "xpack.json", info)
    project_file(source, "assets/layer.txt" if mount == "." else "proof.txt", content)
    env = {**ENV, "BLIT_PACKAGE_KEY": SECRET} if encrypted else ENV
    out = command(BLIT, "build", "--xpack", cwd=source, env=env)
    artifact = Path(out.stdout.decode().strip())
    mode = "debug" if code else "release"
    assert artifact.parent == source / "build" / mode / "xpack", artifact
    data = artifact.read_bytes()
    assert data.startswith(b"BLITPACK") and artifact.suffix == ".xpack", artifact
    if not encrypted:
        alternative = command(BLIT, "build", "--xpack", cwd=source)
        assert Path(alternative.stdout.decode().strip()) == artifact
        assert artifact.read_bytes() == data
        previous = source / "build" / ".previous" / mode / "xpack" / "1" / artifact.name
        assert previous.read_bytes() == data
    shutil.copyfile(artifact, bundle_root / f"{label}.xpack")


with tempfile.TemporaryDirectory(prefix="blit xpacks ") as temporary:
    work = Path(temporary).resolve(strict=True)
    source, game, bundles, release = (work / folder for folder in ("source", "game", "packs", "installed"))
    bundles.mkdir()
    release.mkdir()
    project_file(game, "main.bl", GAME)
    project_file(game, "assets/layer.txt", "base")
    manifest(game, "publish.json", {"name": "Expansion Test", "id": "org.blit.game", "version": "2.5.0"})
    project_file(source / "core", "docs/notes.md", "Development notes")
    project_file(source / "core", "docs/snippet.bl", "not a complete Blit program @")
    pack(source, bundles, "core", "org.blit.core", "isolated", version="1.2.0+round.2")
    pack(source, bundles, "old", "org.blit.core", "obsolete", version="1.0.0-alpha.7")
    pack(source, bundles, "wrong-game", "org.blit.foreign", "wrong", game="org.blit.other")
    pack(source, bundles, "wrong-version", "org.blit.future", "wrong", compatibility=">=3.0.0")
    pack(source, bundles, "bonus", "org.blit.bonus", "bonus", code=True, mount="addons/bonus",
         dependency={"org.blit.core": ">=1.1.0 <2.0.0"})
    pack(source, bundles, "second", "org.blit.second", "second", code=True)
    pack(source, bundles, "overlay", "org.blit.overlay", "overlaid", mount=".")
    pack(source, bundles, "secret", "org.blit.secret", "encrypted", encrypted=True)

    invalid = work / "invalid"
    manifest(invalid, "xpack.json", {"name": "Broken", "id": "org.blit.invalid", "version": "1.2.0",
                                    "game": "org.blit.game", "dependencies": {"org.blit.core": "> banana"}})
    assert b"valid version ranges" in command(BLIT, "build", "--xpack", cwd=invalid, status=1).stderr
    assert not (invalid / "build").exists()

    single = source / "single"
    manifest(single, "xpack.json", {"name": "Single", "id": "org.blit.single", "version": "1.0.0",
                                    "game": "org.blit.game"})
    project_file(single, "only.bl", "fn enter(level : int) print(level) end\n")
    command(BLIT, "build", "--xpack", cwd=single)
    game_error = command(BLIT, "--check", "only.bl", cwd=single, status=1)
    assert b"entry callback enter must take 0 argument" in game_error.stderr, game_error
    project_file(single, "only.bl", "fn enter(a, b) print(a, b) end\n")
    pack_error = command(BLIT, "build", "--xpack", cwd=single, status=1)
    assert b"scene callback enter must take zero or one argument" in pack_error.stderr, pack_error
    shutil.rmtree(single)

    for published in bundles.glob("*.xpack"):
        shutil.copyfile(published, game / published.name)
        shutil.copyfile(published, release / published.name)
    source_result = command(BLIT, "--virtual-time", "main.bl", cwd=game)
    built = Path(command(BLIT, "build", cwd=game).stdout.decode().strip())
    launcher = install(built, release)
    shutil.rmtree(source)
    shutil.rmtree(game)
    shutil.rmtree(bundles)
    assert not list(work.rglob("*.bl"))
    packaged = command(launcher, cwd=work)
    assert not packaged.stderr and not source_result.stderr, (packaged, source_result)
    expected = ["supplies", "supplies", "aux bonus", "aux second", "bonus 1 0.25", "second 1 0.25",
                "bonus 2 0.5", "second 2 0.5", "aux bonus", "bonus 1 1.0", "xpacks verified"]
    assert packaged.stdout.decode().splitlines() == expected and packaged.stdout == source_result.stdout, (
        packaged, source_result)

print("XPack compatibility, trust, streaming, overlays and relocated scenes verified")
