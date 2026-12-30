"""Build source-free release examples and exercise newly built or installed artifacts."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from network_relay import run_match
from publish_support import executable, install


GAMES = {
    "signal-ridge": ("platformer", "platformer course verified"),
    "lantern-courier": ("isometric", "isometric deliveries verified"),
    "physics-sandbox": ("physics_sandbox", "physics sandbox verified"),
    "particle-stress": ("particle_stress", "100000 particles and trails verified"),
    "advanced-blit": ("blit_showcase", "animated blit showcase verified"),
    "scene-transitions": ("scene_transitions", "transition showcase exercised all eight effects"),
    "observatory-console": ("observatory", "observatory language switch and scan verified"),
    "switchback-mine": ("mine", "mine digging and room streaming verified"),
    "tidelight": ("tidelight", "Tidelight pickups, relay, minimap and inventory verified"),
    "ferry": ("ferry", "three ferry crossings complete"),
    "beacon-crossing": ("grid_entities", "Beacon Crossing registry, movement, rendering and removal verified"),
}


def run(args, root, *, environment=None, timeout=30):
    process = subprocess.run(args, cwd=root, env=environment, timeout=timeout, capture_output=True, encoding="utf-8")
    if process.returncode or process.stderr:
        raise RuntimeError(f"{args[0]} exited {process.returncode}\n{process.stdout}\n{process.stderr}")
    return process.stdout


def copy_project(project, source_files):
    project.mkdir()
    for source, name in source_files:
        to = project / name
        to.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(source, to)


def prepare_project(project, name, source_files, *, console=False):
    copy_project(project, source_files)
    manifest = project / "blit.project"
    data = (json.loads(manifest.read_text(encoding="utf-8")) if manifest.exists() else
            {"name": name.replace("-", " ").title(), "id": f"org.blit.{name}", "version": "0.2.0"})
    if console:
        data["windows"] = {"console": True}
    manifest.write_text(json.dumps(data), encoding="utf-8")


def publish(blit, project, name, source_files, artifact_dir, *, console=False):
    prepare_project(project, name, source_files, console=console)
    artifact = Path(run([blit, "build"], project).strip())
    install(artifact, artifact_dir / name)


def game_files(root, source):
    directory = root / "examples" / source
    files = [(path, path.relative_to(directory)) for path in sorted(directory.rglob("*")) if path.is_file()]
    if not files:
        files = [(root / "examples" / f"{source}.bl", "main.bl")]
    if source == "platformer":
        files.append((root / "examples/assets/signal-ridge.ldtk", "assets/signal-ridge.ldtk"))
    if source == "observatory":
        files.extend((root / "examples" / asset, asset)
                     for asset in ("assets/observatory-en.json", "assets/observatory-fr.json"))
    return files


def build_examples(blit, root, output):
    output.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="blit-release-examples-") as temporary:
        work = Path(temporary)
        for name, (source, _) in GAMES.items():
            files = game_files(root, source)
            publish(blit, work / name, name, files, output)
        rules = root / "examples/multiplayer/rules.bl"
        publish(blit, work / "server", "relay-server",
                [(root / "examples/multiplayer/server.bl", "main.bl"), (rules, "rules.bl")],
                output, console=True)
        publish(blit, work / "client", "relay-circuit",
                [(root / "examples/multiplayer/client.bl", "main.bl"), (rules, "rules.bl")], output)
        publish(blit, work / "bot", "relay-protocol-test",
                [(root / "tests/scripts/relay_client.bl", "main.bl"),
                 (rules, "examples/multiplayer/rules.bl")], output, console=True)
        publish(blit, work / "reverse-iteration", "reverse-iteration",
                [(root / "tests/scripts/reverse_iteration.bl", "main.bl")], output, console=True)


def installed_example(output, name):
    project_id = f"org.blit.{name}"
    if sys.platform == "darwin":
        filename = f"{project_id}.app"
    else:
        filename = f"game-{project_id}" + (".exe" if os.name == "nt" else "")
    artifact = output / name / filename
    if not executable(artifact).is_file():
        raise FileNotFoundError(f"Example launcher missing from {artifact}")
    return artifact


def verify_examples(output, *, headless=False, video_driver=None, graphics_timeout=30):
    unexpected_source = next((path for path in output.rglob("*") if path.suffix.lower() == ".bl"), None)
    if unexpected_source:
        raise RuntimeError(f"Unexpected source in the installed examples: {unexpected_source}")
    launchers = {name: installed_example(output, name) for name in GAMES}
    server = installed_example(output, "relay-server")
    client = installed_example(output, "relay-circuit")
    bot = installed_example(output, "relay-protocol-test")
    reverse_iteration = installed_example(output, "reverse-iteration")
    assert run([executable(reverse_iteration), "--blit-virtual-time"], output) == "reverse iteration verified\n"
    print("Source-free reverse iteration verified", flush=True)
    if headless:
        print("Found the graphical packages. Their device tests require a graphics run.", flush=True)
    else:
        env = dict(os.environ)
        if video_driver:
            env["SDL_VIDEODRIVER"] = video_driver
        elif sys.platform.startswith("linux"):
            env.setdefault("SDL_VIDEODRIVER", "offscreen")
        for name, launcher in launchers.items():
            text = run([executable(launcher), "--smoke"], output, environment=env, timeout=graphics_timeout)
            if GAMES[name][1] not in text:
                raise RuntimeError(f"Example {name} did not report the expected completion\n{text}")
            print(text.rstrip(), flush=True)

        def join_board(port):
            text = run([executable(client), "127.0.0.1", str(port), "--smoke"], output,
                       environment=env, timeout=graphics_timeout)
            if "Relay Circuit connection, movement and board verified" not in text:
                raise RuntimeError(f"Graphical relay client failed to move\n{text}")
            print(text.rstrip(), flush=True)

    run_match([executable(server)], [executable(bot)], before_match=None if headless else join_board)
    print(f"Verified example artifacts in {output}", flush=True)
    print(f"Interactive Relay Circuit client: {client}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("blit", type=Path, nargs="?")
    parser.add_argument("root", type=Path, nargs="?")
    parser.add_argument("output", type=Path, nargs="?")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--build-only", action="store_true", help="build the examples without running them")
    mode.add_argument("--verify-only", type=Path, metavar="EXAMPLES", help="run a previously built example tree")
    parser.add_argument("--headless", action="store_true", help="run the network case without opening a window")
    parser.add_argument("--video-driver", help="select the SDL video driver for graphical smoke tests")
    parser.add_argument("--graphics-timeout", type=int, help="seconds allowed per graphical example (default: 30)")
    arguments = parser.parse_args()
    if arguments.graphics_timeout is not None and arguments.graphics_timeout < 1:
        parser.error("--graphics-timeout must be positive")
    if arguments.build_only and (arguments.headless or arguments.video_driver is not None or
                                 arguments.graphics_timeout is not None):
        parser.error("--build-only cannot be combined with verification options")
    if arguments.verify_only:
        if any((arguments.blit, arguments.root, arguments.output)):
            parser.error("--verify-only takes the installed example tree and no build arguments")
        output = arguments.verify_only.resolve()
    else:
        if not all((arguments.blit, arguments.root, arguments.output)):
            parser.error("building the examples requires blit, root and output paths")
        output = arguments.output.resolve()
        build_examples(arguments.blit.resolve(), arguments.root.resolve(), output)
    if arguments.build_only:
        print(f"Built example artifacts in {output}", flush=True)
    else:
        verify_examples(output, headless=arguments.headless, video_driver=arguments.video_driver,
                        graphics_timeout=arguments.graphics_timeout or 30)
