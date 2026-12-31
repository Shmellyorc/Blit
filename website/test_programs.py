"""Check the distributed archives, using isolated working directories."""

import argparse
import os
import subprocess
import tempfile
import time
import zipfile
from pathlib import Path

from examples import ARGS, PROJECTS, files
from ui import OUT, slug


def check(blit, display):
    count = 0
    ran = []
    for projects in PROJECTS.values():
        for key, title, *_ in projects:
            with tempfile.TemporaryDirectory() as path:
                file = next(iter(files(key)))
                with zipfile.ZipFile(OUT / "source" / (slug(key) + ".zip")) as z:
                    assert set(z.namelist()) == set(files(key))
                    z.extractall(path)

                def run(*args):
                    proc = subprocess.run(
                        [blit, *args], cwd=path, capture_output=True, text=True, timeout=100
                    )
                    if proc.returncode or "error[" in proc.stderr or "BL5002" in proc.stderr:
                        raise RuntimeError((key, proc.returncode, proc.stdout, proc.stderr))
                    return proc.stdout

                run("--check", file)
                count += 1
                if key == "expansion":
                    target = subprocess.check_output(
                        [blit, "build", "--xpack"], cwd=Path(path) / "bonus", text=True
                    ).strip()
                    (Path(path) / "bonus.xpack").write_bytes(Path(target).read_bytes())
                    assert "org.blit.demo.bonus" in run(file)
                elif key in {"first-blit", "first-game", "watch"}:
                    if not display:
                        continue
                    with subprocess.Popen([blit, file], cwd=path, stderr=subprocess.PIPE) as proc:
                        try:
                            deadline = time.monotonic() + 20
                            while True:
                                if proc.poll() is not None:
                                    raise RuntimeError((key, proc.returncode, proc.stderr.read()))
                                windows = subprocess.run(
                                    ["xdotool", "search", "--onlyvisible", "--pid", str(proc.pid)],
                                    capture_output=True, timeout=5,
                                )
                                if windows.returncode == 0 and windows.stdout.strip():
                                    break
                                if time.monotonic() >= deadline:
                                    raise TimeoutError((key, "No visible window", windows.stderr))
                                time.sleep(0.05)
                            proc.terminate()  # SDL converts SIGTERM to a close request.
                            _, errors = proc.communicate(timeout=6)
                            assert proc.returncode == 0 and not errors, errors
                        finally:
                            if proc.poll() is None:
                                proc.kill()
                                proc.communicate()
                elif key == "scene_callbacks/main":
                    assert run(file).splitlines() == [
                        "Round score after host award 10",
                        "Round score after local award 12",
                        "Host score 25",
                        "Round score after host award 25",
                        "Round score after local award 27",
                        "Host score 30",
                    ]
                elif key == "ferry/main":
                    assert "three ferry crossings complete" in run(file, "--", "--smoke")
                elif key == "tidelight/main":
                    assert "Tidelight pickups, relay, minimap and inventory verified" in run(file, "--", "--smoke")
                elif key in {
                    "platformer",
                    "isometric",
                    "grid_entities/main",
                    "mine/main",
                    "observatory",
                    "blit_showcase",
                    "particle_stress",
                    "physics_sandbox",
                    "scene_transitions",
                }:
                    run(file, "--", "--smoke")
                elif key == "headless.test":
                    run("test", file)
                elif key in {"multiplayer/server", "multiplayer/client"}:
                    if not display:
                        continue
                    with subprocess.Popen(
                        [blit, "server.bl", "--", "0", "--verify", "port.txt"], cwd=path
                    ) as server:
                        try:
                            port = Path(path) / "port.txt"
                            for _ in range(100):
                                if port.exists() and port.stat().st_size:
                                    break
                                time.sleep(0.05)
                            with subprocess.Popen(
                                [blit, "client.bl", "--", "127.0.0.1", port.read_text().strip()],
                                cwd=path,
                                stderr=subprocess.PIPE,
                            ) as client:
                                time.sleep(1.3)
                                assert client.poll() is None and server.poll() is None
                                client.terminate()
                                _, errors = client.communicate(timeout=5)
                                assert not client.returncode and not errors, errors
                        finally:
                            server.terminate()
                else:
                    result = run(file, *ARGS.get(key, "").split())
                    if key in ["limits", "save", "events"]:
                        assert (
                            result.strip()
                            == {"limits": "100 32.0", "save": "150", "events": "Score 10\nScore 15"}[key]
                        )
                print("ran", title, flush=True)
                ran.append(key)
    print(count, "checked,", len(ran), "run.")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("blit")
    p.add_argument(
        "--xvfb",
        action="store_true",
        help="Run interactive samples on an isolated X display with xdotool",
    )
    args = p.parse_args()
    if not args.xvfb:
        os.environ["SDL_VIDEO_DRIVER"] = "offscreen"
    os.environ["SDL_AUDIO_DRIVER"] = "dummy"
    check(os.path.abspath(args.blit), args.xvfb)
