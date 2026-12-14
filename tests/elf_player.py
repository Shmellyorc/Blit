"""Reject Linux runtime players without an entry point in executable file data."""

import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


blit, player = (Path(name).resolve() for name in sys.argv[1:3])
contents = player.read_bytes()
machine, = struct.unpack_from("<H", contents, 18)
target = {62: "linux-x64", 183: "linux-arm64"}[machine]

with tempfile.TemporaryDirectory(prefix="blit-elf-player-") as temporary:
    project = Path(temporary) / "project"
    project.mkdir()
    (project / "main.bl").write_text('print("game")\n', encoding="utf-8")
    bundles = Path(temporary) / "targets"
    bundle = bundles / target
    (bundle / "bin").mkdir(parents=True)
    (bundle / "runtime.json").write_text(json.dumps({"format": 1, "version": sys.argv[3], "target": target}),
                                        encoding="utf-8")
    candidate = bundle / "bin/blit-player"
    for address in (0, 2**64 - 1):
        data = bytearray(contents)
        struct.pack_into("<Q", data, 24, address)
        candidate.write_bytes(data)
        result = subprocess.run([blit, "build", "--target", target], cwd=project, capture_output=True,
                                env={**os.environ, "BLIT_RUNTIME_DIR": str(bundles)}, timeout=15)
        assert result.returncode == 1 and not result.stdout, (address, result)
        assert b"executable format" in result.stderr, result
        assert not (project / "build").exists()
