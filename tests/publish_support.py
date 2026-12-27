from contextlib import contextmanager
from pathlib import Path
import plistlib
import shutil
import tempfile
import time


def executable(artifact):
    artifact = Path(artifact)
    if artifact.is_dir() and artifact.suffix == ".app":
        with (artifact / "Contents" / "Info.plist").open("rb") as info:
            name = plistlib.load(info)["CFBundleExecutable"]
        return artifact / "Contents" / "MacOS" / name
    return artifact


def install(artifact, destination):
    destination.mkdir(exist_ok=True)
    for item in artifact.parent.iterdir():
        if item.is_dir():
            shutil.copytree(item, destination / item.name)
        else:
            shutil.copy2(item, destination / item.name)
    return destination / artifact.name


@contextmanager
def temporary_output(prefix):
    directory = tempfile.TemporaryDirectory(prefix=prefix)
    try:
        yield directory.name
    finally:
        # Windows can briefly keep a just-exited player mapped. Never ignore cleanup failures.
        for attempt in range(41):
            try:
                directory.cleanup()
                break
            except PermissionError as error:
                if getattr(error, "winerror", None) not in (5, 32) or attempt == 40:
                    raise
                time.sleep(0.05)
