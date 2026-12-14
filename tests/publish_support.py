from pathlib import Path
import plistlib
import shutil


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
