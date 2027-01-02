import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def run(*argv, cwd=None, env=None):
    return subprocess.run(argv, cwd=cwd, env=env, capture_output=True, text=True, encoding="utf-8", timeout=20)


def outcome(result):
    return result.returncode, result.stdout, result.stderr


def check_automatic_publish(blit, root, script, expected):
    config = root / "publish.json"
    manifest = {"name": "Automatic backend", "id": "blit.auto", "version": "0.2.0",
                "package": {"embedded": False}}
    without_compiler = dict(os.environ, PATH=str(root))
    cases = (((), None, "aot"), ((), without_compiler, "jit"),
             (("--backend", "auto", "--cc", "/bin/sh"), None, "jit"),
             (("--backend", "vm"), None, "vm"))
    players = []
    for index, (flags, env, backend) in enumerate(cases, start=1):
        config.write_text(json.dumps(dict(manifest, output=f"build/case-{index}")), encoding="utf-8")
        published = run(blit, "build", *flags, script, cwd=root, env=env)
        assert published.returncode == 0 and not published.stderr, published
        launcher = Path(published.stdout.strip())
        assert launcher.with_name("blit-native.so").exists() == (backend == "aot")
        players.append((launcher, backend))
    explicit = run(blit, "build", "--backend", "aot", script, cwd=root, env=without_compiler)
    assert explicit.returncode == 1 and "cannot start the C compiler" in explicit.stderr, explicit
    assert "'cc'" in explicit.stderr and "linux-" in explicit.stderr, explicit
    source = script.read_bytes()
    script.unlink()
    inspect = root / "inspect.bl"
    inspect.write_text('''import archive
import fs
import system
args := system.arguments()
bundle := archive.open(args[0])
free(args)
mount := archive.mount(bundle, "package")
marker := "package/.blit/backend"
if fs.exists(marker) then print(fs.read_text(marker)) else print("vm") end
archive.unmount(mount)
free(bundle)
''', encoding="utf-8")
    for launcher, backend in players:
        pack = launcher.with_name(launcher.name + ".blpk").relative_to(root)
        inspected = run(blit, inspect, "--", pack, cwd=root)
        assert outcome(inspected) == (0, backend + "\n", ""), inspected
        assert outcome(run(launcher, cwd=root)) == expected
    inspect.unlink()
    script.write_bytes(source)


def check_aot(blit, profiler, emit, player, root, script, expected, counts, motion=False):
    (root / "publish.json").write_text('{"name":"Native regression","id":"blit.regression","version":"0.2.0"}',
                                       encoding="utf-8")
    published = run(blit, "build", "--backend", "aot", script, cwd=root)
    assert published.returncode == 0 and not published.stderr, published
    launcher = Path(published.stdout.strip())
    module = launcher.with_name("blit-native.so")
    assert module.is_file()
    image = root / "kernel.blc"
    assert outcome(run(emit, script, image)) == (0, "", "")
    script.unlink()
    assert outcome(run(launcher)) == expected
    assert outcome(run(launcher, "--blit-vm")) == expected
    assert outcome(run(player, "--aot", module, "--bytecode", image)) == expected
    report = root / "aot.json"
    profiled = run(profiler, "--aot", module, "--bytecode", image, "--output", report)
    assert outcome(profiled) == expected, profiled
    profile = json.loads(report.read_text(encoding="utf-8"))
    assert profile["aot"] == {"enabled": True, "nativeCalls": counts[0], "fallbackCalls": counts[1]}, profile
    if motion:
        assert next(fn["calls"] for fn in profile["functions"] if fn["name"] == "displacement") == 2, profile
    wrong = root / "changed.bl"
    wrong.write_text("print(1)\n", encoding="utf-8")
    other_image = root / "changed.blc"
    assert outcome(run(emit, wrong, other_image)) == (0, "", "")
    rejected = run(player, "--aot", module, "--bytecode", other_image)
    assert rejected.returncode == 1 and "does not match the program image" in rejected.stderr, rejected
    module.rename(root / module.name)
    assert outcome(run(launcher, "--blit-vm")) == expected
    missing = run(launcher)
    assert missing.returncode == 1 and "cannot load the native C module" in missing.stderr, missing
    return profile


def main():
    blit, profiler, emit, player = (Path(arg).resolve() for arg in sys.argv[1:5])
    mode = sys.argv[5] if len(sys.argv) > 5 else "mir"
    scripts = Path(__file__).resolve().parent / "scripts"
    fixture = scripts / "native_integer.bl"
    with tempfile.TemporaryDirectory(prefix="blit-native-") as directory:
        root = Path(directory)
        script = root / "kernel.bl"
        script.write_bytes(fixture.read_bytes())
        expected = (0, "wrapper cleanup\nnative integer functions verified\n", "")
        vm_result = run(blit, "--no-jit", "--debug-memory", script)
        assert outcome(vm_result) == expected, vm_result
        if mode == "aot":
            check_automatic_publish(blit, root, script, expected)
            check_aot(blit, profiler, emit, player, root, script, expected, (6, 4))
        else:
            check_mir(blit, profiler, emit, player, root, script, expected)
    with tempfile.TemporaryDirectory(prefix="blit-motion-") as directory:
        root = Path(directory)
        script = root / "motion.bl"
        script.write_bytes((scripts / "native_motion.bl").read_bytes())
        expected = (0, "native motion and packed records verified\n", "")
        assert outcome(run(blit, "--no-jit", "--debug-memory", script)) == expected
        if mode == "aot":
            check_aot(blit, profiler, emit, player, root, script, expected, (5, 4), motion=True)
        else:
            report = root / "motion.json"
            measured = run(profiler, "--jit", "--output", report, script)
            assert outcome(measured) == expected, measured
            profile = json.loads(report.read_text(encoding="utf-8"))
            jit = profile["jit"]
            assert jit["nativeCalls"] == 5 and jit["fallbackCalls"] == 4, jit
            assert next(fn["calls"] for fn in profile["functions"] if fn["name"] == "displacement") == 2, profile
    with tempfile.TemporaryDirectory(prefix="blit-defaults-") as directory:
        root = Path(directory)
        script = root / "defaults.bl"
        script.write_bytes((scripts / "native_defaults.bl").read_bytes())
        expected = (0, "native defaults verified\n", "")
        assert outcome(run(blit, "--no-jit", "--debug-memory", script)) == expected
        if mode == "aot":
            profile = check_aot(blit, profiler, emit, player, root, script, expected, (7, 1))
        else:
            report = root / "defaults.json"
            image = root / "defaults.blc"
            assert outcome(run(emit, script, image)) == (0, "", "")
            script.unlink()
            assert outcome(run(profiler, "--jit", "--bytecode", image, "--output", report)) == expected
            profile = json.loads(report.read_text(encoding="utf-8"))
            jit = profile["jit"]
            assert jit["compiledFunctions"] == 4 and jit["nativeCalls"] == 7 and jit["fallbackCalls"] == 1, jit
        calls = {fn["name"]: fn["calls"] for fn in profile["functions"]}
        # The supplied wrapper inlines total. A checked remainder falls back after its default ran.
        assert calls["total"] == 3 and calls["supplied"] == 1 and calls["next_part"] == 3, calls
        heap = profile["heap"]
        assert heap["allocations"] == heap["releasesBeforeTeardown"] == 3 and heap["liveBeforeTeardown"] == 0, heap
    print(f"VM and {mode} execution verified for integer kernels, packed-record motion and default parameters")


def check_mir(blit, profiler, emit, player, root, script, expected):
    native_result = run(blit, "--debug-memory", script)
    assert outcome(native_result) == expected, native_result

    report = root / "profile.json"
    profiled = run(profiler, "--output", report, script)
    assert outcome(profiled) == expected, profiled
    jit = json.loads(report.read_text(encoding="utf-8"))["jit"]
    assert jit["enabled"] and jit["compiledFunctions"] == 4 and jit["unsupportedFunctions"] == 1, jit
    assert jit["nativeCalls"] == 6 and jit["fallbackCalls"] == 4, jit
    assert outcome(run(profiler, "--jit", "--no-jit", "--output", report, script)) == expected
    disabled = json.loads(report.read_text(encoding="utf-8"))["jit"]
    assert not disabled["enabled"] and disabled["nativeCalls"] == 0, disabled

    image = root / "kernel.blc"
    assert outcome(run(emit, "--debug", script, image)) == (0, "", "")
    script.unlink()
    assert outcome(run(player, "--debug-memory", "--root", root, "--bytecode", image)) == expected
    assert outcome(run(profiler, "--bytecode", image, "--output", report)) == expected
    assert json.loads(report.read_text(encoding="utf-8"))["jit"]["nativeCalls"] == 6
    for mode in ("--jit", "--no-jit"):
        assert outcome(run(player, mode, "--debug-memory", "--root", root, "--bytecode", image)) == expected

    error = root / "overflow.bl"
    error.write_text("""fn bad(value : int) -> int
    return value * value
end
print(bad(9223372036854775807))
""", encoding="utf-8")
    original = run(blit, "--no-jit", "--diagnostics=json", error)
    assert original.returncode == 1 and "signed integer overflow" in original.stderr, original
    assert outcome(run(blit, "--jit", "--diagnostics=json", error)) == outcome(original)
    print("VM and MIR semantics, native execution, and bailout verified")


if __name__ == "__main__":
    main()
