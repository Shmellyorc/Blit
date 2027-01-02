"""Verify the host, installed tools and a relocated game independently of SDK archives."""

import ctypes
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile


CANDIDATE = "ebb3bf26672e506db1dcc73abaddb644f70e85aa"


def output(*cmd):
    result = subprocess.check_output(cmd, text=True, encoding="utf-8", errors="replace").strip()
    print(result, flush=True)
    return result


def host(target):
    print(CANDIDATE, platform.platform(), platform.machine(), os.environ["RUNNER_ARCH"])
    subprocess.run(["git", "diff", "--exit-code", CANDIDATE, "HEAD", "--", ".",
                    ":(exclude).github/workflows/qualification.yml",
                    ":(exclude)tools/ci/native_receipt.py", ":(exclude)tools/ci/native_receipt.sh"], check=True)
    assert os.environ["RUNNER_ARCH"] == ("X64" if target.endswith("x64") else "ARM64")
    if target.startswith("macos"):
        arch = "x86_64" if target.endswith("x64") else "arm64"
        assert sys.platform == "darwin" and platform.machine() == output("uname", "-m") == arch
        assert output("sysctl", "-in", "sysctl.proc_translated") != "1"
        assert (output("sysctl", "-in", "hw.optional.arm64") == "1") == (arch == "arm64")
        output("sw_vers")
        output("sysctl", "-n", "machdep.cpu.brand_string")
        output("system_profiler", "SPDisplaysDataType")
    elif target == "windows-arm64":
        assert sys.platform == "win32" and platform.machine().lower() == "arm64"
        process, system = ctypes.c_ushort(), ctypes.c_ushort()
        assert ctypes.windll.kernel32.IsWow64Process2(
            ctypes.c_void_p(-1), ctypes.byref(process), ctypes.byref(system))
        print("Process and native machine", hex(process.value), hex(system.value))
        assert process.value == 0 and system.value == 0xaa64
        output("powershell.exe", "-NoProfile", "-Command",
               "Get-CimInstance Win32_Processor | Select-Object Name,Architecture | Format-List; "
               "Get-CimInstance Win32_VideoController | Select-Object Name,DriverVersion | Format-List")
    else:
        assert target == "linux-arm64" and sys.platform == "linux"
        assert platform.machine() == output("uname", "-m") == "aarch64"
        output("cat", "/etc/os-release")
        output("lscpu")


def machine(path, target):
    if target.startswith("macos"):
        slices = {"macos-arm64": ["arm64"], "macos-x64": ["x86_64"], "macos-universal": ["arm64", "x86_64"]}
        assert sorted(output("lipo", "-archs", path).split()) == slices[target]
    else:
        with path.open("rb") as stream:
            data = stream.read(4096)
        if target.startswith("windows"):
            offset = int.from_bytes(data[60:64], "little")
            assert data[offset:offset + 6] == b"PE\0\0\x64\xaa", path
        else:
            assert data[:4] == b"\x7fELF" and data[18:20] == b"\xb7\0", path
    print(target, path.name, hashlib.sha256(path.read_bytes()).hexdigest())


def tools(sdk, target):
    share = sdk / "share/blit"
    assert (share / "sdk-version.txt").read_text().strip() == "0.4.0"
    entries = (share / "sdk-tools.sha256").read_text().splitlines()
    assert len(entries) == 5
    for entry in entries:
        digest, name = entry.split()
        assert hashlib.sha256((sdk / name).read_bytes()).hexdigest() == digest
    for binary in sorted((sdk / "bin").glob("blit*")):
        machine(binary, target)
        assert os.access(binary, os.X_OK)


def receipt(sdk, target):
    suffix = ".exe" if os.name == "nt" else ""
    blit = sdk / "bin" / ("blit" + suffix)
    profiler = sdk / "bin" / ("blitprof" + suffix)
    tools(sdk, target)
    runtime = sdk / "share/blit/targets" / target
    assert json.loads((runtime / "runtime.json").read_text()) == dict(format=1, version="0.4.0", target=target)
    machine(runtime / "bin" / ("blit-player" + suffix), target)
    for suite in ("game_package", "xpack", "input_trace"):
        subprocess.run([sys.executable, "-B", f"tests/{suite}.py", blit], check=True)
    subprocess.run([sys.executable, "-B", "tests/profiler.py", profiler, "cpu", Path.cwd()], check=True)
    with tempfile.TemporaryDirectory(prefix="Native receipt ") as tmp:
        root = Path(tmp).resolve(strict=True)
        project = root / "Maze"
        shutil.copytree("tests/fixtures/dictionary_collision_map", project)
        entry = project / "main.bl"
        with entry.open("a", encoding="utf-8") as script:
            script.write('\nlabel := "runtime"\nlabel += " level"\nassert(label + " 2" == "runtime level 2")\n')
        metadata = dict(name="Maze", id="org.blit.maze", version="1.0.0", entry="main.bl",
                        windows=dict(console=True), package=dict(embedded=False, compression=True))
        (project / "blit.project").write_text(json.dumps(metadata))
        subprocess.run([blit, "--check", "main.bl"], cwd=project, check=True)
        command = [blit, "build", "--backend", "vm", "--target", target]
        artifact = Path(subprocess.check_output(command, cwd=project, encoding="utf-8").strip())
        print("Published", artifact, "from", project, flush=True)
        artifact = artifact.resolve(strict=True)
        assert artifact.is_relative_to(project) and artifact.parent != project, artifact
        moved = root / "Moved Ω"
        artifact.parent.rename(moved)
        shutil.rmtree(project)
        assert not list(moved.rglob("*.bl")) and not list(moved.rglob("blit.project"))
        game = moved / artifact.name
        if game.suffix == ".app":
            game = game / "Contents/MacOS" / ("game-" + game.stem)
        machine(game, target)
        pack, = moved.glob("*.blpk")
        original = pack.read_bytes()
        for state in ("original", "missing", "truncated", "restored"):
            if state == "missing":
                pack.unlink()
            elif state == "truncated":
                pack.write_bytes(original[:7])
            elif state == "restored":
                pack.write_bytes(original)
            result = subprocess.run([game], cwd=root, capture_output=True, timeout=30)
            print(state, result.returncode, result.stdout, result.stderr, flush=True)
            if state in ("missing", "truncated"):
                assert result.returncode and b"BL4101" in result.stderr
            else:
                assert result.returncode == 0 and b"collision map verified" in result.stdout


if __name__ == "__main__":
    action, platform_name, *paths = sys.argv[1:]
    if action == "host":
        host(platform_name)
    elif action == "sdk":
        tools(Path(paths[0]), platform_name)
    elif action == "receipt":
        receipt(Path(paths[0]).resolve(), platform_name)
    else:
        raise SystemExit("Expected host, sdk or receipt")
