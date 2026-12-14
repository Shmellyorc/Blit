import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


SUITE = '''
import test
import time
import random
import json
import "../fixture"

counter := 0
fn update(steps : number, amount : number) -> number
    return steps * amount
end
fn deterministic()
    counter += update(1, 1)
    assert(counter == 1)
    assert(time.elapsed() == 0 and time.scale() == 1)
    reference := random.create(0)
    defer free(reference)
    assert(random.int(0, 100000) == reference.int(0, 100000))
    assert(fixture.sample() == 7)
end

test.run("alpha isolated", fn() -> void
    deterministic()
    await time.wait(3)
    assert(time.elapsed() == 3)
    time.set_scale(0)
    print(json.parse("\\\"\\\\u0000\\\""))
end)

test.run("beta isolated", fn() -> void
    deterministic()
end)

test.run("visible failure", fn() -> void
    assert(false, "expected test diagnostic")
end)

test.run("allocation leak", fn() -> void
    data := []
end)

test.run("after failures", fn() -> void
    deterministic()
end)
'''


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def invoke(blit, cwd, *args):
    return subprocess.run([blit, "test", *args], cwd=cwd, capture_output=True, text=True, timeout=20)


def main():
    blit = Path(sys.argv[1]).resolve()
    with TemporaryDirectory(prefix="blit-test-runner-") as directory:
        root = Path(directory)
        tests = root / "tests"
        nested = tests / "nested"
        nested.mkdir(parents=True)
        (tests / "fixture.bl").write_text("export fn sample() -> number return 7 end\n", encoding="utf-8")
        (tests / "ignored.bl").write_text("not a test source!\n", encoding="utf-8")
        (nested / "cases.test.bl").write_text(SUITE, encoding="utf-8")

        run = invoke(blit, root, "tests", "--json")
        check(run.returncode == 1 and not run.stderr, f"Unexpected exit: {run.returncode} {run.stderr}")
        payload = json.loads(run.stdout)
        check((payload["passed"], payload["failed"], payload["skipped"]) == (3, 2, 0), str(payload))
        cases = {case["name"]: case for case in payload["tests"]}
        check(cases["alpha isolated"]["stdout"] == "\x00\n", str(payload))
        check(cases["after failures"]["status"] == "passed", str(payload))
        check(all(case["duration_ns"] > 0 for case in cases.values()), str(payload))
        check("expected test diagnostic" in cases["visible failure"]["stderr"], str(payload))
        check(cases["allocation leak"]["leaks"] == 1, str(payload))

        filtered = invoke(blit, root, "--filter", "isolated", "--json", "tests")
        check(filtered.returncode == 0 and not filtered.stderr, filtered.stderr)
        counts = json.loads(filtered.stdout)
        check((counts["passed"], counts["failed"], counts["skipped"]) == (2, 0, 3), str(counts))

        unmatched = invoke(blit, root, "tests", "--filter", "no matching fixture", "--json")
        check(unmatched.returncode == 1 and "no matching tests" in unmatched.stderr, unmatched.stderr)
        check(json.loads(unmatched.stdout)["skipped"] == 5, unmatched.stdout)

        console = invoke(blit, root, "tests", "--filter", "beta isolated")
        check(console.returncode == 0 and "PASS " in console.stdout and "1 passed" in console.stdout, str(console))

        duplicate = root / "duplicate.bl"
        duplicate.write_text('import test test.run("duplicate", fn() -> void end) '
                             'test.run("duplicate", fn() -> void end)', encoding="utf-8")
        rejected = invoke(blit, root, str(duplicate), "--json")
        errors = json.loads(rejected.stdout)["tests"]
        check(rejected.returncode == 1 and errors[0]["status"] == "error", str(rejected))
        check("duplicate test name" in errors[0]["stderr"], str(errors))

        missing = invoke(blit, root, "nonexistent", "--json")
        error = json.loads(missing.stdout)["tests"][0]
        check(missing.returncode == 1 and not missing.stderr and error["status"] == "error", str(missing))
        check(error["duration_ns"] is None and "cannot find test path" in error["stderr"], str(error))


if __name__ == "__main__":
    main()
