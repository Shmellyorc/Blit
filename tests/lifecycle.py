"""Exercise automatic lifetimes and explicit ownership on source and packaged programs."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess

from publish_support import temporary_output


ROOT = Path(__file__).parent / "fixtures" / "lifecycle"
CASES = {
    "entity_edges": ["entity lifecycle edge cases verified"],
    "construction": ["factory construction boundaries verified"],
    "callback_failures": ["lifecycle failures released owned resources"],
    "module_order": ["module dependency and shutdown order verified"],
    "grid_collectibles": ["collectible lifetimes verified", "flags shutdown verified", "food shutdown verified", "bus shutdown verified"],
    "ownership": ["ownership claims verified"],
}


def run(command, cwd):
    return subprocess.run(command, cwd=cwd, capture_output=True, text=True, encoding="utf-8", timeout=30)


def check_project(blit, work, name, expected, packages, mir):
    root = work / name
    shutil.copytree(ROOT / name, root)
    for backend in (["--no-jit", "--jit"] if mir else ["--no-jit"]):
        result = run([blit, backend, "--debug-memory", "main.bl"], root)
        assert result.returncode == 0 and result.stdout.splitlines() == expected and not result.stderr, (name, backend, result)
    for backend in packages:
        published = run([blit, "build", "--backend", backend, "main.bl"], root)
        assert published.returncode == 0 and not published.stderr, (name, backend, published)
        player = Path(published.stdout.strip())
        assert player.is_file() and not list(player.parent.rglob("*.bl")), player
        result = run([player], player.parent)
        assert result.returncode == 0 and result.stdout.splitlines() == expected and not result.stderr, (name, backend, result)


def diagnostic(blit, work, name, source, status=1, debug=False, check=False):
    path = work / (name + ".bl")
    path.write_text(source, encoding="utf-8")
    options = ["--diagnostics=json", "--no-jit"]
    if debug:
        options.append("--debug-memory")
    if check:
        options.append("--check")
    result = run([blit, *options, path], work)
    assert result.returncode == status, (name, result)
    events = [json.loads(line) for line in result.stderr.splitlines()]
    assert len(events) == 1, (name, events)
    return events[0]


def check_diagnostics(blit, work):
    event = diagnostic(blit, work, "temporary", '''fn lend(value : array) -> dict
    return {borrow := value}
end
bundle := lend([1, 2])
free(bundle)
''', status=0)
    assert event["code"] == "BL5002" and event["resourceKind"] == "array", event
    assert any("temporary owning value passed to a borrowed parameter" in note["message"] for note in event["related"]), event
    event = diagnostic(blit, work, "repeat", "owner := []\nfree(owner)\nfree(owner)\n", debug=True)
    assert event["code"] == "BL5001" and event["nativeOperation"] == "free", event
    assert event["memoryOperation"] == "repeated release" and event["resourceKind"] == "array", event
    assert [note["location"]["start"]["line"] for note in event["related"]] == [1, 2], event
    event = diagnostic(blit, work, "transfer", "child := []\nowner := {child := child}\nfree(owner)\ncount(child)\n", debug=True)
    assert event["code"] == "BL5001" and event["memoryOperation"] == "stale access", event
    assert event["resourceKind"] == "array" and event["lifetime"] == "owned by collection", event
    assert [note["location"]["start"]["line"] for note in event["related"]] == [1, 3, 2, 2], event
    event = diagnostic(blit, work, "borrow", "owner := {child := []}\nfree(owner.child)\n")
    assert event["code"] == "BL5001" and event["memoryOperation"] == "borrowed release", event
    assert event["lifetime"] == "owned by collection" and event["resourceKind"] == "array", event
    event = diagnostic(blit, work, "async_exit", "import time\nactor := dict {}\n(self : actor) fn exit()\n    await time.frame()\nend\n", check=True)
    assert event["code"] == "BL2002" and "without awaiting" in event["message"], event


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("blit", type=Path)
    parser.add_argument("--no-package", action="store_true")
    parser.add_argument("--all-backends", action="store_true")
    parser.add_argument("--gpu", action="store_true")
    args = parser.parse_args()
    blit = args.blit.resolve()
    packages = [] if args.no_package else ["vm", "jit", "aot"] if args.all_backends else ["vm"]
    with temporary_output(prefix="blit-lifecycle-") as directory:
        work = Path(directory)
        cases = {"callback_compatibility": ["callback compatibility verified"]} if args.gpu else CASES
        for name, expected in cases.items():
            check_project(blit, work, name, expected, packages, args.all_backends)
        if not args.gpu:
            check_diagnostics(blit, work)
    print(f"{len(cases)} lifecycle and ownership projects verified")


if __name__ == "__main__":
    main()
