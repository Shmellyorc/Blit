import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

from input_x11 import exercise


def capture_frame(destination=None):
    from PIL import Image, ImageGrab

    shot = ImageGrab.grab().convert("RGB")
    red, green, blue = shot.split()
    marker = Image.frombytes("L", shot.size, bytes(
        255 if r == 123 and g == 213 and b == 169 else 0
        for r, g, b in zip(red.tobytes(), green.tobytes(), blue.tobytes())))
    if destination:
        shot.save(destination)
    print(json.dumps(marker.getbbox()))


def find_marker(driver, timeout, destination=None):
    command = [sys.executable, "-B", __file__, "--capture"]
    if destination:
        command.append(destination)
    return json.loads(subprocess.check_output(command, env=driver, timeout=timeout))


def drive(xdo, _wait_for, driver):
    timeout = int(driver.get("BLIT_X11_TEST_TIMEOUT", "8"))
    if timeout < 1:
        raise ValueError("BLIT_X11_TEST_TIMEOUT must be positive")
    deadline = time.monotonic() + timeout
    while True:
        try:
            window = xdo("search", "--onlyvisible", "--name", "^Blit Game$").splitlines()[0]
            break
        except (subprocess.CalledProcessError, IndexError):
            if time.monotonic() >= deadline:
                raise
            time.sleep(0.03)
    xdo("windowfocus", "--sync", window)
    original = None
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        original = find_marker(driver, timeout)
        if original:
            break
        time.sleep(0.02)
    assert original, "the project starter did not draw its marker"
    xdo("keydown", "Right")
    destination = None
    deadline = time.monotonic() + timeout
    try:
        while time.monotonic() < deadline:
            destination = find_marker(driver, timeout)
            if destination and destination[0] >= original[0] + 40:
                screenshot = next((arg for arg in sys.argv[5:] if arg != "--packed"), None)
                if screenshot:
                    find_marker(driver, timeout, screenshot)
                break
            time.sleep(0.03)
    finally:
        xdo("keyup", "Right")
    assert destination and destination[0] >= original[0] + 40 and destination[1] == original[1], (
        original, destination)
    xdo("key", "Escape")


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--capture":
        capture_frame(sys.argv[2] if len(sys.argv) > 2 else None)
        sys.exit(0)
    binary, xvfb, xdotool, keyboard = sys.argv[1:5]
    with tempfile.TemporaryDirectory(prefix="blit-starter-x11-") as work:
        directory = Path(work)
        project = directory / "Player Lab"
        subprocess.run([binary, "new", project], capture_output=True, check=True, timeout=8)
        if "--packed" in sys.argv[5:]:
            result = subprocess.run([binary, "build"], cwd=project, text=True, capture_output=True, check=True, timeout=12)
            artifact = Path(result.stdout.strip())
            published = directory / "published"
            artifact.parent.rename(published)
            launcher = published / artifact.name
            shutil.rmtree(project)
            exercise(launcher, xvfb, xdotool, keyboard, directory, drive=drive, success=None, packaged=True)
            print("Packaged project passed native X11 drawing, movement and exit with source removed")
        else:
            exercise(binary, xvfb, xdotool, keyboard, directory, drive=drive,
                     success=None, entry=project / "main.bl")
            print("Generated project passed native X11 drawing, movement and exit")
