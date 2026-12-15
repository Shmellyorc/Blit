"""Measure the release VM and renderer with repeatable Blit workloads."""

import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import statistics
import struct
import subprocess
import zlib


def png_chunk(label, payload):
    return struct.pack(">I", len(payload)) + label + payload + struct.pack(">I", zlib.crc32(label + payload))


def generate_sprite(path):
    pixels = (b"\0" + bytes((130, 191, 218, 255)) * 4) * 4
    header = struct.pack(">IIBBBBB", 4, 4, 8, 6, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", header)
                     + png_chunk(b"IDAT", zlib.compress(pixels)) + png_chunk(b"IEND", b""))


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def metric_stats(values):
    numbers = [value for value in values if value is not None]
    if not numbers:
        return "", ""
    upper = statistics.quantiles(numbers, n=100, method="inclusive")[94] if len(numbers) > 1 else numbers[0]
    return statistics.median(numbers), upper


def verify(name, report, logs, minimum_sprites, sample_count, gpu):
    if not report["complete"] or report["exitCode"] or report["threadCpuNs"] is None:
        raise ValueError(f"Incomplete profile for {name}")
    if report["heap"]["allocations"] != report["heap"]["releases"] or report["heap"]["liveBeforeTeardown"]:
        raise ValueError(f"Managed objects leaked in {name}")
    if sample_count:
        if len(report["frames"]) != sample_count:
            raise ValueError(f"Wrong number of samples for {name}")
        for frame in report["frames"]:
            if frame["sprites"] < minimum_sprites or (gpu and not frame["gpuCompletionNs"]):
                raise ValueError(f"Missing rendered sprites or GPU measurements in {name}")
        return ""
    saved = re.findall(r"^save bytes ([0-9]+)$", logs, re.MULTILINE)
    if (report["physics"]["steps"] != 56 or len(saved) != 1 or int(saved[0]) <= 25000000
            or "packed records, entity churn, physics and coroutines verified" not in logs.splitlines()):
        raise ValueError("Incorrect physics or save workload")
    calls = {function["name"]: function["calls"] for function in report["functions"]}
    if calls.get("actor") != 256 or calls.get("advance_movers") != 56:
        raise ValueError("Incorrect coroutine or packed-record workload")
    return int(saved[0])


def profile_case(config, root, name, script, index, env, *, gpu=False, frames=0, sprites=0, benchmark=False):
    record = config.output / f"{name}-{index:02}.json"
    args = [str(config.profiler.resolve())]
    if not frames:
        args.append("--virtual-time")
    else:
        args += ["--warmup", "20", "--samples", str(frames)]
    if gpu:
        args.append("--gpu")
    args += ["--output", str(record), str(script)]
    if benchmark:
        args += ["--", "--benchmark"]
    if config.perf:
        perf = config.output / f"{name}-{index:02}.perf.csv"
        args = ["perf", "stat", "-x,", "-e", "cycles:u,instructions:u,branches:u,branch-misses:u",
                "-o", str(perf), "--", *args]
    process = subprocess.run(args, cwd=root, env=env, text=True, capture_output=True, timeout=180)
    log = config.output / f"{name}-{index:02}.log"
    log.write_text(process.stdout + process.stderr, encoding="utf-8")
    if process.returncode or process.stderr:
        raise RuntimeError(f"{name} run {index} failed. See {log}.")
    report = json.loads(record.read_text(encoding="utf-8"))
    save_bytes = verify(name, report, process.stdout, sprites, frames, gpu)
    frame_samples = report["frames"]
    wall_median, wall_p95 = metric_stats([f["wallNs"] for f in frame_samples])
    cpu_median, cpu_p95 = metric_stats([f["threadCpuNs"] for f in frame_samples])
    gpu_median, gpu_p95 = metric_stats([f["gpuCompletionNs"] for f in frame_samples])
    print(f"{name} run {index} verified", flush=True)
    return {
        "workload": name, "trial": index, "wall_ns": report["wallNs"], "thread_cpu_ns": report["threadCpuNs"],
        "warmup_frames": report["warmupFrames"], "sampled_frames": report["sampledFrames"],
        "frame_wall_median_ns": wall_median, "frame_wall_p95_ns": wall_p95,
        "frame_cpu_median_ns": cpu_median, "frame_cpu_p95_ns": cpu_p95,
        "gpu_completion_median_ns": gpu_median, "gpu_completion_p95_ns": gpu_p95,
        "draw_calls": report["graphics"]["drawCalls"], "sprites": report["graphics"]["sprites"],
        "gpu_submissions": report["graphics"]["gpuSubmissions"], "physics_steps": report["physics"]["steps"],
        "save_bytes": save_bytes,
        "allocations": report["heap"]["allocations"], "releases": report["heap"]["releases"],
        "peak_live_objects": report["heap"]["peakLiveObjects"], "command": json.dumps(args),
    }


def run(config):
    config.output = config.output.resolve()
    config.output.mkdir(parents=True)
    repo = Path(__file__).resolve().parent.parent
    work = config.output / "workloads"
    work.mkdir()
    simulation = work / "simulation.bl"
    rendering = work / "rendering.bl"
    particles = work / "particle_stress.bl"
    for source, dest in [(repo / "tests/benchmarks/simulation.bl", simulation),
                         (repo / "tests/benchmarks/rendering.bl", rendering),
                         (repo / "examples/particle_stress.bl", particles)]:
        shutil.copyfile(source, dest)
    generate_sprite(work / "sprite.png")
    headless_env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless"}
    render_env = os.environ.copy()
    if platform.system() == "Linux":
        render_env.setdefault("SDL_VIDEODRIVER", "offscreen")
    metadata = {
        "host": platform.uname()._asdict(),
        "profiler": str(config.profiler.resolve()),
        "profiler_sha256": sha256(config.profiler),
        "workload_sha256": {path.name: sha256(path) for path in sorted(work.iterdir())},
        "trials": config.runs,
        "perf_user_space_events": config.perf,
        "sdl_gpu_driver": render_env.get("SDL_GPU_DRIVER"),
        "sdl_video_driver": render_env.get("SDL_VIDEODRIVER"),
        "vulkan_driver_files": render_env.get("VK_DRIVER_FILES"),
        "simulation": {"warmup_steps": 8, "simulation_steps_after_warmup": 48, "movers": 100000,
                       "entities": 5000, "replacements_per_step": 128, "physics_bodies": 385,
                       "coroutines": 256, "updates_per_coroutine": 16},
    }
    (config.output / "environment.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    rows = []
    for trial in range(1, config.runs + 1):
        rows.append(profile_case(config, work, "simulation", simulation, trial, headless_env))
        for gpu in (False, True):
            suffix = "fenced" if gpu else "throughput"
            rows.append(profile_case(config, work, "sprites-" + suffix, rendering, trial, render_env,
                                     gpu=gpu, frames=50, sprites=10000))
            rows.append(profile_case(config, work, "particles-" + suffix, particles, trial, render_env,
                                     gpu=gpu, frames=60, sprites=100000, benchmark=True))
    with (config.output / "summary.csv").open("w", newline="", encoding="utf-8") as output:
        writer = csv.DictWriter(output, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profiler", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--perf", action="store_true", help="collect Linux user-space hardware counter events")
    config = parser.parse_args()
    if config.runs < 1:
        parser.error("--runs must be at least one")
    try:
        run(config)
    except (OSError, ValueError, RuntimeError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
