import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


BLIT = Path(sys.argv[1]).resolve()
PACKAGE = "--no-package" not in sys.argv[2:]
ENV = {key: value for key, value in os.environ.items() if key not in ("BLIT_RUNTIME_DIR", "BLIT_PACKAGE_KEY")}
if "BLIT_TEST_RUNTIME_DIR" in ENV:
    ENV["BLIT_RUNTIME_DIR"] = ENV["BLIT_TEST_RUNTIME_DIR"]


def blueprint(component=None):
    # One panel, with an optional authoring dependency at the flattened root.
    name = component.encode("utf-8") if component else b""
    strings = bytes((1, len(name))) + name if name else b"\0"
    resources, patches, node, refs = b"\0", b"\0", bytes((1, 0, 0, 0, 0, 0)), b"\0"
    components = bytes((1, 0, 0)) if component else b"\0"
    body = strings + resources + patches + node + refs + components
    return struct.pack("<8sHHII", b"BLITUI\0\0", 1, 0, len(body), zlib.crc32(body)) + body


def run(directory, *args):
    return subprocess.run([str(BLIT), *args], cwd=directory, env=ENV, capture_output=True,
                          text=True, encoding="utf-8", timeout=30)


def main():
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        assets = root / "assets"
        assets.mkdir()
        first, middle, last = "assets/hud.ui", "assets/quest.ui", "assets/item.ui"
        paths = [root / name for name in (first, middle, last)]
        paths[0].write_bytes(blueprint(middle))
        paths[1].write_bytes(blueprint(last))
        paths[2].write_bytes(blueprint())
        checked = run(assets, "ui", "check", first, "--root", str(root))
        assert checked.returncode == 0, checked.stderr

        paths[2].write_bytes(blueprint(first))
        checked = run(root, "ui", "check", first)
        chain = f"{first} -> {middle} -> {last} -> {first}"
        assert checked.returncode == 1 and checked.stderr.strip() == f"circular UI blueprint dependency: {chain}"

        paths[2].write_bytes(blueprint(last))
        checked = run(root, "ui", "check", first)
        assert checked.returncode == 1 and checked.stderr.strip() == f"circular UI blueprint dependency: {last} -> {last}"

        paths[2].unlink()
        checked = run(root, "ui", "check", first)
        chain = f"{first} -> {middle} -> {last}"
        assert checked.returncode == 1 and checked.stderr.strip().endswith(chain)

        if PACKAGE:
            (root / "main.bl").write_text(
                'import fs\nassert(fs.exists("assets/hud.ui"))\nprint("blueprint asset packaged")\n',
                encoding="utf-8",
            )
            paths[2].write_bytes(blueprint(first))
            rejected = run(root, "build", "--backend", "vm", "main.bl")
            assert rejected.returncode != 0 and "circular UI blueprint dependency" in rejected.stderr, rejected.stderr
            paths[2].write_bytes(blueprint())
            accepted = run(root, "build", "--backend", "vm", "main.bl")
            assert accepted.returncode == 0, accepted.stderr
            game = Path(accepted.stdout.rstrip().splitlines()[-1])
            assert game.is_file() and not list(game.parent.rglob("*.bl"))
            replay = subprocess.run([str(game)], cwd=game.parent, env=ENV, capture_output=True,
                                    text=True, encoding="utf-8", timeout=30)
            assert replay.returncode == 0 and replay.stdout.strip() == "blueprint asset packaged", replay.stderr


if __name__ == "__main__":
    main()
