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
        setup = root / "setup.bl"
        setup.write_text('import image\nasset := image.create(2, 2, #112233)\n'
                         'image.save(asset, "same-size.bmp")\nfree(asset)\n', encoding="utf-8")
        subprocess.run([blit, setup], cwd=root, env=env, check=True, capture_output=True, timeout=15)
        same_size = root / "same-size.bmp"
        # Two writes can share a timestamp at the filesystem's clock resolution.
        initial_time = 1_600_000_000_000_000_000
        os.utime(same_size, ns=(initial_time, initial_time))
        initial = same_size.stat()
        for name, frames, amplitude in (("first.wav", 2400, 16000), ("second.wav", 4800, -16000)):
            with wave.open(str(root / name), "wb") as audio:
                audio.setparams((2, 2, 48000, frames, "NONE", "not compressed"))
                audio.writeframes(struct.pack("<hh", amplitude, amplitude) * frames)
        result = subprocess.run([blit, *flags, "--debug-memory", entry], cwd=root, env=env,
                                text=True, capture_output=True, timeout=15)
        assert (result.returncode, result.stdout, result.stderr) == (0, "Asset watch replacement verified\n", ""), result
        final = same_size.stat()
        assert final.st_size == initial.st_size and final.st_mtime_ns != initial.st_mtime_ns, final
