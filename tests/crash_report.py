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


def terminate_at_ready(command, ready, report, settle):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
        try:
            deadline = time.monotonic() + 8
            while not ready.exists() and child.poll() is None and time.monotonic() < deadline:
                time.sleep(0.01)
            assert ready.exists() and child.poll() is None, child.stderr.read() if child.poll() is not None else command
            time.sleep(settle)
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


def terminate_suspended(command_for_report, ready, report):
    # The ready file becomes visible during write_text. A loaded runner can
    # deliver the signal before the child advances into the awaited native.
    for attempt, settle in enumerate((0.05, 0.25, 1.0)):
        ready.unlink(missing_ok=True)
        attempt_report = report if not attempt else report.with_suffix(f".{attempt}.json")
        context = terminate_at_ready(command_for_report(attempt_report), ready, attempt_report, settle)
        if context.get("nativeOperation") != "write_text":
            return context, attempt_report
    raise AssertionError(f"Child never advanced beyond its readiness write: {context}")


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
        context, _ = terminate_suspended(lambda output: [BINARY, "--crash-report", output, active],
                                         root / "ready", report)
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
            context, report = terminate_suspended(
                lambda output: [executable(package), "--blit-crash-report", output], package.parent / "ready", report
            )
            assert context["file"] == "scripts/entry.bl" and context["line"] == 4, context
            assert context["function"] == "<module>" and context["nativeOperation"] == "wait", context
            assert str(root) not in report.read_text(encoding="utf-8")

print("Crash reports, exclusive creation, and termination status verified")
