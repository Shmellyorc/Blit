"""Run workspace discovery checks with python3 tests/manual/ui_workspace_discovery.py PATH_TO_BLIT."""

import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile


def prepare_workspace(root, *, symlinks):
    assets = root / "assets"
    nested = assets / "nested"
    nested.mkdir(parents=True)
    pixel = b"\x00\x00\xff\x00"
    bitmap = (struct.pack("<2sIHHI", b"BM", 54 + len(pixel), 0, 0, 54) +
              struct.pack("<IiiHHIIiiII", 40, 1, 1, 1, 24, 0, len(pixel), 0, 0, 0, 0) + pixel)
    files = ["assets/Zebra.bmp", "assets/nested/café.bmp"]
    files.extend(f"assets/nested/tile-{index:03}.bmp" for index in range(129))
    for name in [*files, "assets/.hidden.bmp"]:
        (root / name).write_bytes(bitmap)

    missing = "assets/missing.bmp"
    links = []
    if symlinks:
        targets = {"image-link.bmp": root / "outside.bmp", "directory-link": nested,
                   "broken-link.bmp": assets / "absent.bmp"}
        (root / "outside.bmp").write_bytes(bitmap)
        for name, target in targets.items():
            (assets / name).symlink_to(target, target_is_directory=target == nested)
        (assets / "discovered-link.bmp").symlink_to("Zebra.bmp")
        links = [f"assets/{name}" for name in targets]

    locations = [*links, missing, "assets/nested", "assets", "assets/nested", missing, *links]
    manifest = {"version": 1, "name": "Discovery", "assets": locations,
                "resources": {"preview": "assets/nested/café.bmp"}}
    (root / "discovery.uiproject").write_text(json.dumps(manifest), encoding="utf-8")
    source = "assets/nested/tile-008.bmp"
    refreshed = sorted({*files, missing} - {source})
    script = root / "discovery.bl"
    script.write_text(f'''import fs
import ui

fn check(project : dict, paths : array, issues : array)
    catalog := ui.project_assets(project)
    defer free(catalog)
    assert(count(catalog.assets) == count(paths))
    assert(count(catalog.issues) == count(issues))
    for index in count(paths) then
        assert(catalog.assets[index].path == paths[index], catalog.assets[index].path)
        assert(catalog.assets[index].kind == "image")
    end
    for index in count(issues) then
        assert(catalog.issues[index].path == issues[index], catalog.issues[index].path)
    end
end

project := ui.open_project("discovery.uiproject")
original_paths := {json.dumps(files, ensure_ascii=False, indent=4)}
original_issues := {json.dumps([*links, missing])}
check(project, original_paths, original_issues)
free(original_issues)
free(original_paths)
fs.move("{source}", "{missing}")
current_paths := {json.dumps(refreshed, ensure_ascii=False, indent=4)}
current_issues := {json.dumps(links)}
check(project, current_paths, current_issues)
free(current_issues)
free(current_paths)
free(project)
print("Workspace discovery verified")
''', encoding="utf-8")
    return script


def check_discovery(compiler):
    with tempfile.TemporaryDirectory(prefix="blit workspace discovery ") as directory:
        root = Path(directory)
        script = prepare_workspace(root, symlinks=os.name != "nt")
        result = subprocess.run([compiler, "--debug-memory", script.name], cwd=root,
                                capture_output=True, text=True, encoding="utf-8", timeout=30)
        assert result.returncode == 0 and not result.stderr, (result.stdout, result.stderr)
        assert result.stdout.strip() == "Workspace discovery verified", result.stdout
        print(result.stdout.strip())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("blit", type=Path)
    check_discovery(parser.parse_args().blit.resolve())
