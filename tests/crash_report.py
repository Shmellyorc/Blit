import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time


BINARY = Path(sys.argv[1]).resolve()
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
        with subprocess.Popen([BINARY, "--crash-report", report, active],
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
            try:
                deadline = time.monotonic() + 8
                while not (root / "ready").exists() and child.poll() is None and time.monotonic() < deadline:
                    time.sleep(0.01)
                assert (root / "ready").exists() and child.poll() is None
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
        context = event["context"]
        assert Path(context["file"]) == active and context["line"] == 4, context
        assert context["function"] == "<module>" and context["nativeOperation"] == "wait", context

print("Crash reports, exclusive creation, and termination status verified")
