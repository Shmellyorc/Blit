"""Run the Relay Circuit gameplay protocol across three headless OS processes."""

import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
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
            return int(port[1])
        time.sleep(0.01)
    raise RuntimeError(f"relay server did not report a bound port within {timeout} seconds")


def stop(process):
    if process.poll() is None:
        process.kill()


def run_match(server_command, client_command, *, startup_timeout=5, simulate=False, before_match=None):
    env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless"}
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    with tempfile.TemporaryDirectory(prefix="blit-relay-") as directory, ExitStack() as stack:
        port_file = Path(directory) / "port.txt"
        server = stack.enter_context(subprocess.Popen([*server_command, "0", "--verify", port_file],
                                     env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8"))
        stack.callback(stop, server)
        port = readiness(server, port_file, startup_timeout)
        if before_match is not None:
            before_match(port)
        ports = [port, port]
        if simulate:
            from network_sim import local_relay

            relay = stack.enter_context(local_relay(port, links=2, latency=0.035, jitter=0.015, loss=1, seed=7))
            finished = threading.Event()
            worker = threading.Thread(target=relay.service, args=(finished.is_set,))
            worker.start()

            def stop_relay():
                finished.set()
                worker.join()

            stack.callback(stop_relay)
            ports = relay.ports()
        clients = []
        for name, endpoint in zip(("north", "south"), ports):
            game = stack.enter_context(subprocess.Popen([*client_command, str(endpoint), name],
                                       env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding="utf-8"))
            stack.callback(stop, game)
            clients.append((name, game))
        if simulate:
            # Lose the initial flight, then allow the retransmission and the
            # graceful disconnect to finish under latency and jitter.
            deadline = time.monotonic() + 3
            while not relay.dropped:
                if time.monotonic() >= deadline:
                    raise RuntimeError("simulated relay never received a connection datagram")
                time.sleep(0.002)
            relay.loss = 0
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
        if simulate:
            stop_relay()
            if not (relay.forwarded and relay.dropped and not relay.overflow):
                raise RuntimeError(f"unexpected simulation counts ({relay.forwarded}, {relay.dropped}, {relay.overflow})")
            print(f"simulated relay forwarded {relay.forwarded} and dropped {relay.dropped} datagrams")


def run(binary, root, startup_timeout=5, simulate=False):
    shell = [binary, "--root", str(root)]
    run_match(shell + [root / "examples/multiplayer/server.bl", "--"],
              shell + [root / "tests/scripts/relay_client.bl", "--"],
              startup_timeout=startup_timeout, simulate=simulate)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("--startup-timeout", type=int, default=5,
                        help="seconds allowed for the server to bind its port (default: 5)")
    parser.add_argument("--simulate", action="store_true", help="test with latency, jitter and packet loss")
    arguments = parser.parse_args()
    if arguments.startup_timeout < 1:
        parser.error("--startup-timeout must be positive")
    root = arguments.root.resolve()
    sys.path.insert(0, str(root / "tools"))
    run(arguments.binary, root, arguments.startup_timeout, arguments.simulate)
