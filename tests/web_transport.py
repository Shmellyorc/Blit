"""Independent loopback servers for HTTP, verified TLS, and RFC 6455 framing."""

import base64
from contextlib import contextmanager
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import shutil
import ssl
import struct
import subprocess
import sys
import threading
import tempfile
import time
import traceback


GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, *args):
        self.errors = []
        self.tls_context = None
        super().__init__(*args)

    def process_request_thread(self, request, client_address):
        if self.tls_context is not None:
            try:
                request.settimeout(5)
                request = self.tls_context.wrap_socket(request, server_side=True)
            except OSError:
                self.shutdown_request(request)
                return
        super().process_request_thread(request, client_address)

    def handle_error(self, request, client_address):
        self.errors.append(traceback.format_exc())


@contextmanager
def serving(server):
    stop = threading.Event()
    server.timeout = 0.1

    def accept_requests():
        while not stop.is_set():
            server.handle_request()

    thread = threading.Thread(target=accept_requests, daemon=True)
    thread.start()
    try:
        yield
    finally:
        stop.set()
        thread.join(timeout=2)
        if thread.is_alive():
            raise RuntimeError("loopback listener did not stop")


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def handle(self):
        try:
            super().handle()
        except (BrokenPipeError, ConnectionAbortedError, ConnectionResetError, ssl.SSLEOFError):
            if getattr(self, "path", "") == "/echo" and self.headers.get("Upgrade", "").lower() == "websocket":
                raise

    def reply(self, status, data, **headers):
        self.send_response(status)
        self.send_header("Content-Length", str(len(data)))
        for name, value in headers.items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        try:
            if self.headers.get("Upgrade", "").lower() == "websocket":
                self.websocket()
            elif self.path == "/redirect":
                self.reply(302, b"", Location="/small")
            elif self.path == "/large":
                self.reply(200, b"L" * 128)
            elif self.path == "/chunked":
                self.send_response(200)
                self.send_header("Transfer-Encoding", "chunked")
                self.end_headers()
                self.wfile.write(b"20\r\n" + b"L" * 32 + b"\r\n0\r\n\r\n")
            elif self.path == "/slow":
                time.sleep(0.25)
                self.reply(200, b"later")
            elif self.path == "/small":
                self.reply(200, b"S\x00\xff*", ServerFixture="independent")
            else:
                self.reply(404, b"unmatched")
        except (BrokenPipeError, ConnectionAbortedError, ConnectionResetError, ssl.SSLError):
            if self.path.startswith("/echo"):
                raise

    def do_POST(self):
        size = int(self.headers.get("Content-Length", "0"))
        assert self.path == "/echo" and size == 4
        assert self.headers.get("Authorization") == "Bearer loopback-fixture"
        data = self.rfile.read(size)
        assert data == bytes((10, 0, 255, 234))
        self.reply(201, data)

    def check_method(self):
        assert self.path == f"/method/{self.command}"
        self.reply(204, b"")

    do_HEAD = do_PUT = do_PATCH = do_DELETE = do_OPTIONS = check_method

    def send_frame(self, opcode, payload=b"", final=True):
        length = len(payload)
        first = (0x80 if final else 0) | opcode
        if length < 126:
            header = bytes((first, length))
        elif length <= 65535:
            header = bytes((first, 126)) + struct.pack("!H", length)
        else:
            header = bytes((first, 127)) + struct.pack("!Q", length)
        self.wfile.write(header + payload)

    def read_frame(self):
        header = self.rfile.read(2)
        assert len(header) == 2, header
        first, second = header
        assert second & 0x80, header
        length = second & 0x7F
        if length == 126:
            length = struct.unpack("!H", self.rfile.read(2))[0]
        elif length == 127:
            length = struct.unpack("!Q", self.rfile.read(8))[0]
        assert length <= 131072, length
        mask = self.rfile.read(4)
        payload = self.rfile.read(length)
        assert len(mask) == 4 and len(payload) == length
        return first & 0xF, bytes(c ^ mask[i & 3] for i, c in enumerate(payload))

    def websocket(self):
        self.connection.settimeout(5)
        key = self.headers["Sec-WebSocket-Key"]
        assert key and self.headers["Sec-WebSocket-Version"] == "13"
        token = hashlib.sha1((key + GUID).encode("ascii")).digest()
        self.send_response(101)
        self.send_header("Upgrade", "websocket")
        self.send_header("Connection", "Upgrade")
        self.send_header("Sec-WebSocket-Accept", base64.b64encode(token).decode("ascii"))
        self.end_headers()
        self.close_connection = True
        if self.path == "/large":
            self.send_frame(2, b"x" * 80)
            return
        if self.path == "/bad-text":
            self.send_frame(1, b"\xff")
            return
        self.send_frame(1, b"caf\xc3", final=False)
        self.send_frame(9, b"probe")
        self.send_frame(0, b"\xa9")
        seen = set()
        for _ in range(2):
            opcode, data = self.read_frame()
            if opcode == 10:
                assert data == b"probe"
            else:
                assert opcode == 2 and len(data) == 90000
                assert data[0] == 11 and data[44200] == 255 and data[-1] == 90
                assert sum(data) == 356
            seen.add(opcode)
        assert seen == {2, 10}
        self.send_frame(2, bytes((1, 255)), final=False)
        self.send_frame(0, bytes((0, 99)))
        assert self.read_frame() == (1, b"")
        opcode, data = self.read_frame()
        assert opcode == 8 and data == struct.pack("!H", 1000) + b"done"
        self.send_frame(8, data)


def certs(directory, tool):
    def openssl(*args):
        subprocess.run([tool, *args], check=True, capture_output=True, cwd=directory, timeout=10)

    (directory / "req.cnf").write_text("[req]\ndistinguished_name=dn\n[dn]\n", encoding="ascii")
    openssl("req", "-config", "req.cnf", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
            "-subj", "/CN=Blit Loopback CA", "-addext", "basicConstraints=critical,CA:TRUE",
            "-addext", "keyUsage=critical,keyCertSign,cRLSign", "-addext", "subjectKeyIdentifier=hash",
            "-keyout", "ca.key", "-out", "ca.pem")
    openssl("req", "-config", "req.cnf", "-new", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=localhost",
            "-keyout", "site.key", "-out", "site.csr")
    (directory / "site.ext").write_text(
        "basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\n"
        "subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\n"
        "subjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid,issuer\n", encoding="ascii")
    openssl("x509", "-req", "-days", "2", "-in", "site.csr", "-CA", "ca.pem", "-CAkey", "ca.key",
            "-CAcreateserial", "-extfile", "site.ext", "-out", "site.pem")


def run(binary, root, openssl):
    env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless", "NO_PROXY": "localhost,127.0.0.1", "no_proxy": "localhost,127.0.0.1"}
    env.pop("DISPLAY", None)
    env.pop("WAYLAND_DISPLAY", None)
    with tempfile.TemporaryDirectory(prefix="blit-web-") as tmp, Server(("127.0.0.1", 0), Handler) as plain, \
            Server(("127.0.0.1", 0), Handler) as secure:
        directory = Path(tmp)
        print("Generating loopback TLS certificates", flush=True)
        certs(directory, openssl)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(directory / "site.pem", directory / "site.key")
        secure.tls_context = context
        with serving(plain), serving(secure):
            http_port, tls_port = plain.server_address[1], secure.server_address[1]
            fixtures = [
                ("http_client.bl", [f"http://127.0.0.1:{http_port}", f"https://localhost:{tls_port}",
                                    f"https://127.0.0.1:{tls_port}"],
                 "HTTP transfer limits, redirects and HTTPS verification passed"),
                ("ws_client.bl", [f"ws://127.0.0.1:{http_port}", f"wss://localhost:{tls_port}"],
                 "fragmented WebSocket messages and secure WebSocket verified"),
            ]
            for name, arguments, expected in fixtures:
                path = directory / name
                shutil.copyfile(root / "tests/scripts" / name, path)
                print(f"Running {name}", flush=True)
                result = subprocess.run([binary, path, "--", *arguments], env=env,
                                        text=True, capture_output=True, timeout=12)
                if result.returncode or result.stderr or result.stdout != expected + "\n":
                    raise RuntimeError(f"{name} exited {result.returncode}\n{result.stdout}\n{result.stderr}")
                print(result.stdout, end="", flush=True)
            if plain.errors or secure.errors:
                raise RuntimeError("".join(plain.errors + secure.errors))


if __name__ == "__main__":
    run(sys.argv[1], Path(sys.argv[2]).resolve(), sys.argv[3] if len(sys.argv) > 3 else "openssl")
