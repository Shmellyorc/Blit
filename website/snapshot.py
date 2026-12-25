"""Keep one copy of the validated manual and search index for each stable SDK."""

import json
import re
import zipfile

from ui import BASE, DATA, FAVICON_LINK, GIT, OUT, SCRIPT_HASH, STYLE_HASH, VERSION, VERSIONS, edition_links, icon, site_header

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


def archived_turn(match):
    # Keep the archived titles, targets and source archives intact.
    links = re.sub(r"(<a\b[^>]*>)← ", lambda m: m[1] + icon("arrow-left"), match[0])
    return re.sub(r" →(</a>)", lambda m: icon("arrow-right") + m[1], links)


def restore(items):
    stable = [row["tag_name"].removeprefix("v") for row in items if not row["prerelease"]]
    latest = next((row for row in items if not row["prerelease"]), None)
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
        historical_example = f"{GIT}/blob/v{version}/examples/ui_showcase.bl"
        with zipfile.ZipFile(archive) as bundle:
            for name in bundle.namelist():
                data = bundle.read(name)
                if name == f"search-{version}.json":
                    rows = json.loads(data)
                    for row in rows:
                        if row[1] == "/examples/ui-showcase/":
                            row[1] = historical_example
                    data = json.dumps(rows, ensure_ascii=False, separators=(",", ":")).encode()
                else:
                    if not re.fullmatch(
                        r"(docs|stdlib)/" + re.escape(version) + r"/([a-z0-9_-]+/)*index.html", name
                    ):
                        raise ValueError(f"Unexpected manual entry {name}")
                    text = data.decode().replace("<head>", '<head><meta name="robots" content="noindex">', 1)
                    text = text.replace('<link rel="icon" href="/assets/mark.svg">', FAVICON_LINK, 1)
                    section = "/" + name.split("/")[0] + "/"
                    url = "/" + name.removesuffix("index.html")
                    text = re.sub(r"<header(?: [^>]*)?>.*?</header>",
                                  lambda _: site_header(url, section, latest) + edition_links(section, url), text, count=1, flags=re.S)
                    text = re.sub(r"/assets/style\.css\?v=[a-f0-9]+", "/assets/style.css?v=" + STYLE_HASH, text)
                    text = re.sub(r"/assets/site\.js\?v=[a-f0-9]+", "/assets/site.js?v=" + SCRIPT_HASH, text)
                    text = re.sub(r'<nav class="turn"[^>]*>.*?</nav>', archived_turn, text, flags=re.S)
                    # The historical manual links to this example's source at its release tag.
                    text = text.replace('href="/examples/ui-showcase/"',
                                        f'href="{historical_example}"')
                    data = text.encode()
                dest = OUT / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)


if __name__ == "__main__":
    snapshot()
