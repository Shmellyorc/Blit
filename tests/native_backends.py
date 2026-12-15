import json
from pathlib import Path
import subprocess
import sys
import tempfile


def run(*argv, cwd=None):
    return subprocess.run(argv, cwd=cwd, capture_output=True, text=True, encoding="utf-8", timeout=20)


def outcome(result):
    return result.returncode, result.stdout, result.stderr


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
    print(f"VM and {mode} execution verified for integer kernels and packed-record motion")


def check_mir(blit, profiler, emit, player, root, script, expected):
    native_result = run(blit, "--jit", "--debug-memory", script)
    assert outcome(native_result) == expected, native_result

    report = root / "profile.json"
    profiled = run(profiler, "--jit", "--output", report, script)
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
