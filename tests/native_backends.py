import json
from pathlib import Path
import subprocess
import sys
import tempfile


def run(*argv):
    return subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", timeout=20)


def outcome(result):
    return result.returncode, result.stdout, result.stderr


def main():
    blit, profiler, emit, player = (Path(arg).resolve() for arg in sys.argv[1:5])
    fixture = Path(__file__).resolve().parent / "scripts" / "native_integer.bl"
    with tempfile.TemporaryDirectory(prefix="blit-native-") as directory:
        root = Path(directory)
        script = root / "kernel.bl"
        script.write_bytes(fixture.read_bytes())
        expected = (0, "wrapper cleanup\nnative integer functions verified\n", "")
        vm_result = run(blit, "--no-jit", "--debug-memory", script)
        assert outcome(vm_result) == expected, vm_result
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
