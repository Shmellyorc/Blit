"""Keep one copy of the validated manual and search index for each stable SDK."""

import json
import re
import zipfile

from ui import BASE, DATA, OUT, VERSION, VERSIONS, version_links

EDITIONS = BASE / "editions"


def snapshot():
    from validate import validate

    validate()
    items = json.loads((DATA / "releases.json").read_text())
    tags = {row["tag_name"].removeprefix("v") for row in items if not row["prerelease"]}
    if VERSION not in tags:
        return
    EDITIONS.mkdir(exist_ok=True)
    archive = EDITIONS / f"{VERSION}.zip"
    if archive.exists():
        return
    paths = [OUT / f"search-{VERSION}.json"]
    for kind in ("docs", "stdlib"):
        paths.extend(sorted((OUT / kind / VERSION).rglob("index.html")))
    with zipfile.ZipFile(archive, "x", compression=zipfile.ZIP_DEFLATED) as bundle:
        for path in paths:
            bundle.writestr(path.relative_to(OUT).as_posix(), path.read_bytes())
    print(f"Saved {len(paths)} files for Blit {VERSION}")


def restore(items):
    stable = [row["tag_name"].removeprefix("v") for row in items if not row["prerelease"]]
    archives = {}
    for version in stable:
        if version == VERSION:
            continue
        if not re.fullmatch(r"\d+\.\d+\.\d+", version):
            raise ValueError(f"Unexpected stable version {version}")
        archive = EDITIONS / f"{version}.zip"
        if not archive.exists():
            raise ValueError(f"Missing archived manual for Blit {version}")
        archives[version] = archive
    VERSIONS[:] = list(dict.fromkeys(stable + [VERSION])) if stable else [VERSION]
    for version, archive in archives.items():
        with zipfile.ZipFile(archive) as bundle:
            for name in bundle.namelist():
                data = bundle.read(name)
                if name != f"search-{version}.json":
                    if not re.fullmatch(
                        r"(docs|stdlib)/" + re.escape(version) + r"/([a-z0-9_-]+/)*index.html", name
                    ):
                        raise ValueError(f"Unexpected manual entry {name}")
                    text = data.decode().replace("<head>", '<head><meta name="robots" content="noindex">', 1)
                    section = "/" + name.split("/")[0] + "/"
                    text = re.sub(
                        r'(<details class="versions">.*?<div>).*?(?=<a href="/changelog/")',
                        lambda m: m[1] + version_links(section),
                        text,
                        count=1,
                    )
                    data = text.encode()
                dest = OUT / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)


if __name__ == "__main__":
    snapshot()
