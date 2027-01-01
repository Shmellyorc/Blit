import json
from pathlib import Path
import subprocess
import sys
import tempfile


PROFILER = Path(sys.argv[1]).resolve()
MODE = sys.argv[2]
ROOT = Path(sys.argv[3]).resolve()


def execute(root, script, *options):
    report_directory = root / "reports"
    report_directory.mkdir(exist_ok=True)
    report_path = report_directory / "report.json"
    result = subprocess.run([PROFILER, *options, "--output", report_path, script],
                            capture_output=True, encoding="utf-8", timeout=20)
    assert result.returncode == 0 and not result.stderr, result
    report = json.loads(report_path.read_text(encoding="utf-8"))
    assert report["complete"] and report["exitCode"] == 0 and report["version"] == 1, report
    return result.stdout, report


with tempfile.TemporaryDirectory(prefix="blit profiles ") as temporary:
    root = Path(temporary)
    entry = root / "workload.bl"
    if MODE == "cpu":
        entry.write_text("""import time
import audio
import fs
import physics
import image
import animation
import particles

staged := fs.list("reports")
staged_count := count(staged)
free(staged)
assert(staged_count == 1, "profile report must be staged in the destination directory")

fn sum_of(n : number) -> number
    value := 0
    for k in n then
        value += k
    end
    return value
end

fn wrapped(n : number) -> number
    return sum_of(n)
end

worker_done := false

sheet := image.create(2, 1, #ffffffff)
image.save(sheet, "profile-sprite.bmp")
loaded := image.load("profile-sprite.bmp")
free(sheet)
definition := animation.create(loaded, 1, 1)
free(loaded)
frames : array[int] = [0, 1]
animation.add(definition, "loop", frames, fps = 10)
free(frames)
player := animation.instance(definition)
animation.play(player, "loop")
free(definition)
emitter := particles.create(8)
particles.burst(emitter, 2)

fn worker()
    await time.wait(0.035)
    assert(wrapped(20000) == 199990000)
    print("resumed")
    worker_done = true
end

worker()
assert(wrapped(1000000) == 499999500000)
await time.wait(0.15)
await worker_done
free(player)
free(emitter)
for i in 32 then
    item := [i]
    free(item)
end
audio.start(offline = true)
pcm := audio.render(8192)
assert(count(pcm) == 16384)
free(pcm)
earth := physics.world(automatic = false)
for i in 5 then
    physics.update(world = earth)
end
free(earth)
print("profile workload complete")
""", encoding="utf-8")
        output, report = execute(root, entry)
        assert output == "resumed\nprofile workload complete\n", output
        assert report["wallNs"] >= 145000000 and report["threadCpuNs"] > 0, report
        assert report["threadCpuNs"] < report["wallNs"], report
        calls = {fn["name"]: fn for fn in report["functions"]}
        assert calls["worker"]["calls"] == 1 and calls["wrapped"]["calls"] == calls["sum_of"]["calls"] == 2, calls
        assert calls["sum_of"]["selfCpuNs"] >= 100000, calls
        assert calls["sum_of"]["selfCpuNs"] == calls["sum_of"]["inclusiveCpuNs"], calls
        assert calls["wrapped"]["inclusiveCpuNs"] - calls["wrapped"]["selfCpuNs"] == calls["sum_of"]["inclusiveCpuNs"], calls
        # A short coroutine call can finish within one thread CPU clock tick.
        worker_children = calls["worker"]["inclusiveCpuNs"] - calls["worker"]["selfCpuNs"]
        assert 0 <= worker_children <= calls["wrapped"]["inclusiveCpuNs"], calls
        assert report["heap"]["allocations"] > 33 and report["heap"]["releases"] == report["heap"]["allocations"], report
        assert report["heap"]["liveBeforeTeardown"] == 0 and report["heap"]["peakLiveObjects"] >= 1, report
        assert report["audio"]["mixedFrames"] == 8192 and report["audio"]["callbacks"] > 0, report
        assert report["physics"]["steps"] == report["physics"]["timedSteps"] == 5, report
        for section in ("animation", "particles"):
            assert report[section]["schedulerTicks"] > 0 and report[section]["threadCpuNs"] >= 0, report
        assert report["graphics"]["gpuCompletionNs"] is None and report["frames"] == [], report
        assert report["graphics"]["batches"] == report["graphics"]["tilemapItems"] == 0, report
        calls = {f'{fn.get("library", "")}.{fn["name"]}': fn for fn in report["native"]}
        assert calls["physics.update"]["calls"] == 5 and calls["audio.render"]["calls"] == 1, calls
        assert calls["image.load"]["calls"] == 1, calls

        _, scenes = execute(root, ROOT / "tests/scripts/scene_layers.bl", "--virtual-time")
        assert any("/scenes/" in fn["file"].replace("\\", "/") for fn in scenes["functions"]), scenes

        entry.write_text("""fn initial() -> int return 7 end
fn score(value : int = initial()) -> int return value end
assert(score(8) == 8 and score() == 7 and score() == 7)
""", encoding="utf-8")
        _, defaults = execute(root, entry, "--virtual-time")
        calls = {fn["name"]: fn["calls"] for fn in defaults["functions"]}
        assert calls["initial"] == 2 and calls["score"] == 3, calls

        # A failure in a dynamically compiled scene keeps its own source location.
        damaged = root / "damaged.bl"
        damaged.write_text("fn enter()\n    print(missing)\nend\n", encoding="utf-8")
        entry.write_text('import scene\nscene.add("damaged.bl")\n', encoding="utf-8")
        report_path = root / "failure.json"
        result = subprocess.run([PROFILER, "--root", root, "--output", report_path, "--", entry],
                                capture_output=True, encoding="utf-8", timeout=20)
        assert result.returncode == 1, result
        assert "damaged.bl:2:11: error[BL2002]" in result.stderr.splitlines()[0], result.stderr
        assert "workload.bl:2:1" in result.stderr, result.stderr
        failure = json.loads(report_path.read_text(encoding="utf-8"))
        assert failure["complete"] and failure["exitCode"] == 1, failure
    else:
        assert MODE == "gpu"
        entry.write_text("""import window
import canvas
import draw
import image
import physics
import system

window.create(120, 80, "Profile", hidden = true)
// Creating a target must keep uploads and batches connected to the profiler.
scratch := canvas.create(32, 32)
free(scratch)
sprite := image.create(3, 3, #ffd37fff)
earth := physics.world(automatic = false)
for frame in 6 then
    draw.clear(#203020ff)
    for index in 40 then
        draw.blit(sprite, vec2(2 + index, 4))
    end
    physics.update(world = earth)
    window.present()
end
shot := system.screenshot()
assert(image.get_pixel(shot, 2, 4) == #ffd37fff)
free(shot)
free(sprite)
free(earth)
window.close()
print("profile graphics complete")
""", encoding="utf-8")
        output, report = execute(root, entry, "--gpu", "--virtual-time", "--warmup", "2", "--samples", "2")
        assert output == "profile graphics complete\n", output
        assert report["warmupFrames"] == report["sampledFrames"] == 2 and report["presentedFrames"] == 6, report
        assert report["graphics"]["gpuRequested"] and report["graphics"]["driver"] in {
            "vulkan", "metal", "direct3d12"}, report
        assert report["graphics"]["sprites"] == 240 and report["graphics"]["drawCalls"] >= 6, report
        assert report["graphics"]["batches"] >= 6 and report["graphics"]["vertexUploads"] >= 6, report
        assert report["graphics"]["textureUploads"] >= 1 and report["graphics"]["uploadBytes"] > 0, report
        assert report["graphics"]["gpuTimedSubmissions"] == report["graphics"]["gpuSubmissions"] >= 6, report
        assert report["graphics"]["gpuCompletionNs"] > 0, report
        assert [frame["frame"] for frame in report["frames"]] == [3, 4], report
        for frame in report["frames"]:
            assert frame["sprites"] == 40 and frame["physicsSteps"] == 1 and frame["drawCalls"] >= 1, frame
            assert frame["atlasPages"] >= 1 and frame["liveHeapBytes"] > 0, frame
            assert frame["wallNs"] >= frame["gpuCompletionNs"] > 0 and frame["threadCpuNs"] >= 0, frame
        assert sum(frame["threadCpuNs"] for frame in report["frames"]) <= report["threadCpuNs"], report
print(f"{MODE} profiling workload verified")
