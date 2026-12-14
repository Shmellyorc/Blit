"""Exercise Blit sockets against Python's independent socket implementation."""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import socket
import subprocess
import sys


def stream_peer(listener):
    conn, _ = listener.accept()
    with conn:
        conn.settimeout(5)
        result = bytearray()
        while chunk := conn.recv(32):
            result.extend(chunk)
        assert result == bytes((0, 217, 255, 13)), result
        conn.sendall(b"Z[\\")
        conn.shutdown(socket.SHUT_WR)


def packet_peer(receiver):
    result, remote = receiver.recvfrom(32)
    assert result == bytes((0, 217, 255, 13)), result
    receiver.sendto(bytes((137, 0, 1, 255)), remote)


def run(binary, path):
    env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless"}
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    with socket.socket() as listener, socket.socket(type=socket.SOCK_DGRAM) as receiver:
        listener.bind(("127.0.0.1", 0))
        receiver.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(6)
        receiver.settimeout(6)
        with ThreadPoolExecutor(2) as threads:
            stream = threads.submit(stream_peer, listener)
            packet = threads.submit(packet_peer, receiver)
            result = subprocess.run([binary, path, "--", str(listener.getsockname()[1]), str(receiver.getsockname()[1])],
                                    env=env, text=True, capture_output=True, timeout=8)
            if result.returncode or result.stderr or result.stdout != "independent TCP and UDP peers verified\n":
                raise RuntimeError(f"Blit exited {result.returncode}\n{result.stdout}\n{result.stderr}")
            stream.result()
            packet.result()
            print(result.stdout, end="")


if __name__ == "__main__":
    run(sys.argv[1], Path(sys.argv[2]).resolve())
