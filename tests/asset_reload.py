"""Verify development asset reload with the worker and with virtual time."""

import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave


blit = Path(sys.argv[1]).resolve()
fixture = (Path(__file__).parent / "scripts" / "asset_reload.bl").read_text(encoding="utf-8")
env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless"}

for flags in ((), ("--virtual-time",)):
    with tempfile.TemporaryDirectory(prefix="blit-asset-reload-") as directory:
        root = Path(directory)
        entry = root / "main.bl"
        entry.write_text(fixture, encoding="utf-8")
        for name, frames, amplitude in (("first.wav", 2400, 16000), ("second.wav", 4800, -16000)):
            with wave.open(str(root / name), "wb") as audio:
                audio.setparams((2, 2, 48000, frames, "NONE", "not compressed"))
                audio.writeframes(struct.pack("<hh", amplitude, amplitude) * frames)
        result = subprocess.run([blit, *flags, "--debug-memory", entry], cwd=root, env=env,
                                text=True, capture_output=True, timeout=15)
        assert (result.returncode, result.stdout, result.stderr) == (0, "Asset watch replacement verified\n", ""), result
