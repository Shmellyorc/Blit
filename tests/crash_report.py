import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

from publish_support import executable

BINARY = Path(sys.argv[1]).resolve()


def terminate_at_ready(command, ready, report):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
        try:
            deadline = time.monotonic() + 8
            while not ready.exists() and child.poll() is None and time.monotonic() < deadline:
                time.sleep(0.01)
            assert ready.exists() and child.poll() is None, child.stderr.read() if child.poll() is not None else command
            time.sleep(0.05)
            child.send_signal(signal.SIGABRT)
            assert child.wait(timeout=5) == -signal.SIGABRT, child.stderr.read().decode(errors="replace")
        finally:
            if child.poll() is None:
                child.kill()
                child.wait(timeout=5)
    event = json.loads(report.read_text(encoding="utf-8"))
    assert event["version"] == 1 and event["status"] == "crashed", event
    assert event["reason"] == "SIGABRT" and event["code"] == signal.SIGABRT, event
    return event["context"]


with tempfile.TemporaryDirectory(prefix="blit crashes ") as temporary:
    root = Path(temporary).resolve()
    normal = root / "normal.bl"
    normal.write_text('print("normal")\n', encoding="utf-8")
    finished = root / "normal.json"
    result = subprocess.run([BINARY, "--crash-report", finished, normal],
                            capture_output=True, encoding="utf-8", timeout=8)
    assert result.returncode == 0 and result.stdout == "normal\n" and not result.stderr, result
    assert json.loads(finished.read_text(encoding="utf-8")) == {"version": 1, "status": "exited", "exitCode": 0}
    exists = subprocess.run([BINARY, "--diagnostics=json", "--crash-report", finished, normal],
                            capture_output=True, timeout=8)
    assert exists.returncode == 1 and not exists.stdout, exists
    assert json.loads(exists.stderr)["code"] == "BL6003"
    assert json.loads(finished.read_text(encoding="utf-8"))["status"] == "exited"

    if os.name != "nt":
        import resource
        _, hard = resource.getrlimit(resource.RLIMIT_CORE)
        resource.setrlimit(resource.RLIMIT_CORE, (0, hard))
        active = root / "suspended ζ.bl"
        active.write_text('import fs\nimport time\nfs.write_text("ready", "ready")\nawait time.wait(20)\n', encoding="utf-8")
        report = root / "signal.json"
        context = terminate_at_ready([BINARY, "--crash-report", report, active], root / "ready", report)
        assert Path(context["file"]) == active and context["line"] == 4, context
        assert context["function"] == "<module>" and context["nativeOperation"] == "wait", context

        if "--no-package" not in sys.argv:
            project = root / "game"
            scripts = project / "scripts"
            scripts.mkdir(parents=True)
            entry = scripts / "entry.bl"
            entry.write_text(active.read_text(encoding="utf-8"), encoding="utf-8")
            (project / "publish.json").write_text('{"name":"Crash fixture","id":"org.blit.crash-fixture","version":"1.0.0",'
                                                   '"entry":"scripts/entry.bl"}')
            built = subprocess.run([BINARY, "build", "--backend", "vm"], cwd=project,
                                   capture_output=True, text=True, timeout=15)
            assert not built.returncode and not built.stderr, built
            package = Path(built.stdout.strip())
            entry.unlink()
            report = root / "package.json"
            context = terminate_at_ready([executable(package), "--blit-crash-report", report], package.parent / "ready", report)
            assert context["file"] == "scripts/entry.bl" and context["line"] == 4, context
            assert context["function"] == "<module>" and context["nativeOperation"] == "wait", context
            assert str(root) not in report.read_text(encoding="utf-8")

print("Crash reports, exclusive creation, and termination status verified")
