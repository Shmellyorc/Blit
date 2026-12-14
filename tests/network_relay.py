"""Run the Relay Circuit gameplay protocol across three headless OS processes."""

import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time


def readiness(server, port_file, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if server.poll() is not None:
            stdout, stderr = server.communicate()
            raise RuntimeError(f"relay server exited {server.returncode} before startup\n{stdout}\n{stderr}")
        try:
            port = re.fullmatch(r"(\d+)\n", port_file.read_text(encoding="utf-8"))
        except FileNotFoundError:
            port = None
        if port and 0 < int(port[1]) < 65536:
            return port[1]
        time.sleep(0.01)
    raise RuntimeError(f"relay server did not report a bound port within {timeout} seconds")


def stop(process):
    if process.poll() is None:
        process.kill()


def run_match(server_command, client_command, *, startup_timeout=5):
    env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless"}
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    with tempfile.TemporaryDirectory(prefix="blit-relay-") as directory, ExitStack() as stack:
        port_file = Path(directory) / "port.txt"
        server = stack.enter_context(subprocess.Popen([*server_command, "0", "--verify", port_file],
                                     env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8"))
        stack.callback(stop, server)
        port = readiness(server, port_file, startup_timeout)
        clients = []
        for name in ("north", "south"):
            game = stack.enter_context(subprocess.Popen([*client_command, port, name],
                                       env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8"))
            stack.callback(stop, game)
            clients.append((name, game))
        for name, game in clients:
            out, err = game.communicate(timeout=9)
            if game.returncode or err or out != f"relay client {name} delivered\n":
                raise RuntimeError(f"relay client {name} exited {game.returncode}\n{out}\n{err}")
            print(out, end="")
        out, err = server.communicate(timeout=5)
        if server.returncode or err or out.splitlines() != [
            f"relay server ready {port}", "relay server verified two deliveries"
        ]:
            raise RuntimeError(f"relay server exited {server.returncode}\n{out}\n{err}")
        print(out.splitlines()[-1])


def run(binary, root, startup_timeout=5):
    shell = [binary, "--root", str(root)]
    run_match(shell + [root / "examples/multiplayer/server.bl", "--"],
              shell + [root / "tests/scripts/relay_client.bl", "--"],
              startup_timeout=startup_timeout)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("--startup-timeout", type=int, default=5,
                        help="seconds allowed for the server to bind its port (default: 5)")
    arguments = parser.parse_args()
    if arguments.startup_timeout < 1:
        parser.error("--startup-timeout must be positive")
    run(arguments.binary, arguments.root.resolve(), arguments.startup_timeout)
