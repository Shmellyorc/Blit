"""Exercise the optional Blit Steamworks ABI without requiring a Steam session."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from publish_support import executable

blit, fixture = (Path(name).resolve() for name in sys.argv[1:3])
env = {**os.environ, "SDL_VIDEODRIVER": "blit_headless"}


def run(*args, expected=0, settings=None, cwd):
    result = subprocess.run(args, cwd=cwd, env=env if settings is None else settings,
                            capture_output=True, text=True, timeout=15)
    assert result.returncode == expected, result
    return result


with tempfile.TemporaryDirectory(prefix="blit-steam-") as temporary:
    root = Path(temporary)
    game = root / "game"
    workshop = root / "workshop"
    game.mkdir()
    workshop.mkdir()
    (game / "publish.json").write_text(json.dumps({"name": "Steam Bridge", "id": "org.blit.bridge", "version": "1.0.0"}))
    (workshop / "xpack.json").write_text(json.dumps({"name": "Workshop", "id": "org.blit.workshop", "version": "1.0.0",
                                                    "game": "org.blit.bridge"}))
    (workshop / "proof.txt").write_text("Valve transport fixture")
    archive = Path(run(blit, "build", "--xpack", cwd=workshop).stdout.strip())
    archive.replace(workshop / "content.xpack")
    (workshop / "broken.xpack").write_bytes(b"bad")

    entry = game / "main.bl"
    entry.write_text("import steam\nassert(1 + 1 == 2)\n")
    missing = {**env, "BLIT_STEAM_BRIDGE": str(root / "missing-module")}
    assert not run(blit, entry, cwd=game, settings=missing).stderr
    entry.write_text("import steam\nsteam.init()\n")
    assert "optional Steamworks bridge is not installed" in run(blit, entry, cwd=game, expected=1, settings=missing).stderr
    configured = {**env, "BLIT_STEAM_BRIDGE": str(fixture), "BLIT_FIXTURE_WORKSHOP": str(workshop)}
    assert "bridge ABI is incompatible" in run(blit, entry, expected=1, cwd=game,
                                               settings={**configured, "BLIT_FIXTURE_STEAM_ABI": "1"}).stderr
    assert "Steam client is not running" in run(blit, entry, expected=1, cwd=game,
                                              settings={**configured, "BLIT_FIXTURE_STEAM_STOPPED": "1"}).stderr
    entry.write_text((Path(__file__).parent / "scripts" / "steam_bridge.bl").read_text(encoding="utf-8"), encoding="utf-8")
    tested = run(blit, entry, cwd=game, settings=configured)
    assert tested.stdout == "Steam bridge integration verified\n" and not tested.stderr, tested
    if "--no-package" not in sys.argv:
        package = Path(run(blit, "build", "--backend", "vm", cwd=game).stdout.strip())
        entry.unlink()
        tested = run(executable(package), cwd=package.parent, settings=configured)
        assert tested.stdout == "Steam bridge integration verified\n" and not tested.stderr, tested
