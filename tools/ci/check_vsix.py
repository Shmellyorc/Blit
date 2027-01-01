"""Verify the Blit extension archive against the checked-in sources and lockfile."""

import json
from pathlib import Path, PurePosixPath
import sys
import zipfile


def verify(path, manifest_path):
    root = Path(__file__).resolve().parents[2]
    extension = root / "editors/vscode"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    packages = json.loads((extension / "package-lock.json").read_text(encoding="utf-8"))["packages"]
    with zipfile.ZipFile(path) as archive:
        if archive.testzip() is not None:
            raise ValueError("Invalid VSIX member checksum")
        members = archive.namelist()
        names = set(members)
        if len(names) != len(members):
            raise ValueError("Duplicate VSIX member")
        for name in names:
            relative = PurePosixPath(name)
            if relative.is_absolute() or ".." in relative.parts or "\\" in name:
                raise ValueError(f"Invalid VSIX member path {name}")
        for name in ("extension.vsixmanifest", "[Content_Types].xml"):
            archive.getinfo(name)
        if archive.read("extension/package.json") != manifest_path.read_bytes():
            raise ValueError("VSIX package manifest differs from the configured SDK manifest")
        contributions = manifest["contributes"]
        schema = "schemas/blit.project.schema.json"
        if contributions["jsonValidation"] != [
            {"fileMatch": "blit.project", "url": "./" + schema},
            {"fileMatch": [], "url": "https://raw.githubusercontent.com/Shmellyorc/Blit/main/" + schema},
        ]:
            raise ValueError("Expected the bundled and live Blit project schema associations")
        snippets = [str(PurePosixPath(snippet["path"])) for snippet in contributions.get("snippets", [])]
        icons = [str(PurePosixPath(icon)) for language in contributions["languages"]
                 for icon in language.get("icon", {}).values()]
        for name in ("extension.js", "sdk.js", "language-configuration.json", "syntaxes/blit.tmLanguage.json",
                     manifest["icon"], *icons, *snippets):
            if archive.read(f"extension/{name}") != (extension / name).read_bytes():
                raise ValueError(f"VSIX file differs from the source: {name}")
        if archive.read("extension/LICENSE.txt") != (root / "LICENSE").read_bytes():
            raise ValueError("VSIX license differs from the project license")
        if archive.read(f"extension/{schema}") != (root / schema).read_bytes():
            raise ValueError("VSIX schema differs from the SDK schema")
        for directory, locked in packages.items():
            if not directory or locked.get("dev"):
                continue
            prefix = f"extension/{directory}/"
            dependency = json.loads(archive.read(f"{prefix}package.json"))
            if dependency["version"] != locked["version"]:
                raise ValueError(f"VSIX dependency version differs from the lockfile: {directory}")
            if not any(name.startswith(prefix) and name[len(prefix):].lower().split(".")[0] in
                       ("license", "licence", "copying") for name in names):
                raise ValueError(f"VSIX dependency license is missing: {directory}")
    print(f"Verified {manifest['publisher']}.{manifest['name']} {manifest['version']} and its dependency licenses")


if __name__ == "__main__":
    verify(Path(sys.argv[1]), Path(sys.argv[2]))
