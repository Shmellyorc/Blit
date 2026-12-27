"""Exercise recursive collection even on a builder with a statically linked engine."""

import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile


blit, player, compiler = (Path(arg).resolve() for arg in sys.argv[1:4])
target, version = sys.argv[4:6]
tools = Path(__file__).resolve().parents[1] / "tools"
system = set((tools / "linux-system.txt").read_text().split())
loader = Path("/lib64/ld-linux-x86-64.so.2" if target == "linux-x64" else "/lib/ld-linux-aarch64.so.1")
clean = {"LC_ALL": "C", "LD_BIND_NOW": "1", "HOME": "/tmp", "SDL_VIDEO_DRIVER": "offscreen",
         "SDL_AUDIO_DRIVER": "dummy"}


def launch(game, cwd):
    # Independently check what the loader really mapped. No SDK, PATH,
    # LD_LIBRARY_PATH, cache, or working-directory lookup is necessary.
    output = subprocess.check_output([loader, "--inhibit-cache", "--list", game], cwd=cwd, env=clean, text=True)
    core = {}
    for name, path in re.findall(r"\s+(\S+) => (.*?) \(0x", output):
        if name in system:
            core[name] = Path(path)
        else:
            assert Path(path).resolve() == game.parent / "lib" / name, output
    assert "not found" not in output and "libc.so.6" in core, output
    result = subprocess.check_output([game], cwd=cwd, env=clean, timeout=15)
    # Also execute with only the glibc files mounted where user namespaces
    # are available. Sanitizer runtimes require extra host facilities.
    wrap = shutil.which("bwrap")
    if wrap and "libasan" not in output:
        args = [wrap, "--unshare-all", "--die-with-parent", "--ro-bind", loader, loader,
                "--proc", "/proc", "--dev", "/dev", "--tmpfs", "/tmp", "--chdir", "/tmp"]
        if subprocess.run([wrap, "--unshare-all", "--ro-bind", "/", "/", "/bin/true"],
                          capture_output=True).returncode == 0:
            for path in core.values():
                args.extend(["--ro-bind", path, path])
            isolated = subprocess.check_output([*args, "--ro-bind", game.parent, "/game", "/game/" + game.name],
                                               env=clean, timeout=15)
            assert isolated == result
    return result


def publish(*, missing=None):
    result = subprocess.run([blit, "build", "--target", target, "--backend", "vm"], cwd=project,
                            env={**os.environ, "BLIT_RUNTIME_DIR": str(bundles)}, capture_output=True, timeout=15)
    if missing:
        assert result.returncode == 1 and not result.stdout, result
        assert b"BL4101" in result.stderr and missing.encode() in result.stderr, result
        assert not (project / "build").exists()
        return None
    assert result.returncode == 0, result
    return Path(result.stdout.decode().strip())


with tempfile.TemporaryDirectory(prefix="blit Linux package ") as temporary:
    root = Path(temporary).resolve()
    project = root / "project"
    project.mkdir()
    (project / "main.bl").write_text('''import fs
import text
import font
assert(fs.read_text("data.txt") == "relocated")
assert(text.upper("straße") == "STRASSE")
face := font.default()
assert(font.measure("سلام", vec2.ZERO, face, 24).x > 0)
free(face)
print("runtime data ready")
''', encoding="utf-8")
    (project / "data.txt").write_text("relocated")
    bundles = root / "targets"
    bundle = bundles / target
    (bundle / "bin").mkdir(parents=True)
    (bundle / "runtime.json").write_text(json.dumps({"format": 1, "version": version, "target": target}))
    source = root / "linked"
    lib = source / "lib"
    lib.mkdir(parents=True)

    def cc(output, code, *flags):
        subprocess.run([compiler, "-x", "c", "-", "-o", output, *flags], input=code, text=True, check=True)

    leaf, middle = "libleaf.so.7", "libmiddle.so.3"
    cc(lib / leaf, "int leaf(void){return 42;}", "-shared", "-fPIC", "-Wl,-soname," + leaf)
    cc(lib / middle, "int leaf(void); int middle(void){return leaf();}",
       "-shared", "-fPIC", "-Wl,-soname," + middle, "-L" + str(lib), "-l:" + leaf)
    cc(source / "player", "int middle(void); int main(void){return middle()!=42;}",
       "-L" + str(lib), "-l:" + middle, "-Wl,-rpath-link," + str(lib), "-Wl,--disable-new-dtags,-rpath,$ORIGIN/lib")
    notice = root / "notices"
    notice.write_text("Fixture dependencies")
    staged = root / "collected"
    collect = [sys.executable, "-B", tools / "linux_runtime.py", source / "player", target, staged,
               "--notices", notice]
    subprocess.run(collect, check=True)
    assert {p.name for p in (staged / "lib").iterdir()} >= {leaf, middle}
    inventory = (staged / "DEPENDENCIES.txt").read_text()
    assert leaf in inventory and middle in inventory and "blit-player GLIBC_" in inventory
    (lib / leaf).unlink()
    assert subprocess.run(collect, capture_output=True).returncode != 0
    shutil.move(staged / "lib", bundle / "lib")
    shutil.move(staged / "DEPENDENCIES.txt", bundle / "DEPENDENCIES.txt")
    candidate = bundle / "bin/blit-player"
    shutil.move(source / "player", candidate)
    shutil.rmtree(source)
    for name in (leaf, middle, "DEPENDENCIES.txt"):
        item = bundle / name if name.endswith(".txt") else bundle / "lib" / name
        item.rename(root / name)
        publish(missing=name)
        (root / name).rename(item)
    dependency = bundle / "lib" / leaf
    original = dependency.read_bytes()
    tampered = bytearray(original)
    struct.pack_into("<H", tampered, 18, 183 if target == "linux-x64" else 62)
    dependency.write_bytes(tampered)
    publish(missing=leaf)
    dependency.write_bytes(original.replace(leaf.encode(), b"libleaf.so.8"))
    publish(missing=leaf)
    dependency.write_bytes(original)
    linked = candidate.read_bytes()
    candidate.write_bytes(linked.replace(b"$ORIGIN/lib", b"/unsafe/lib"))
    publish(missing="executable format")
    candidate.write_bytes(linked.replace(str(loader).encode(), b"/" + b"z" * (len(str(loader)) - 1)))
    publish(missing="executable format")
    candidate.write_bytes(linked)
    probe = publish()
    assert (probe.parent / "lib" / leaf).read_bytes() == original
    assert b"Fixture dependencies" in (probe.parent / "LICENSES.txt").read_bytes()
    assert launch(probe, root) == b""
    shutil.rmtree(bundles)
    shutil.rmtree(project / "build")

    # The real development player and its build-time payload must work too.
    result = subprocess.check_output([blit, "build", "--target", target, "--backend", "vm"], cwd=project,
                                     env={k: v for k, v in os.environ.items() if k != "BLIT_RUNTIME_DIR"}, text=True)
    built = Path(result.strip())
    moved = root / "relocated game"
    shutil.move(built.parent, moved)
    shutil.rmtree(project)
    assert not any(moved.rglob("*.bl"))
    game = moved / built.name
    assert launch(game, root) == b"runtime data ready\n"
    assert subprocess.check_output(["./" + game.name], cwd=moved, env=clean) == b"runtime data ready\n"
    assert str(player.parent).encode() not in subprocess.check_output(["readelf", "-d", game])

print("Linux transitive imports, missing libraries, ABI, runtime data and clean relocation verified")
