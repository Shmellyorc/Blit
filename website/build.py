"""Generate the complete site, including local search data."""

import argparse
import json
import re
import shutil
import subprocess
import sys

from lxml import html

import examples
import manual
import overview
import project
from ui import (
    BASE,
    CATALOG,
    DOMAIN,
    OUT,
    PAGES,
    VERSION,
    VERSIONS,
    render,
)


def search(url, title, body):
    root = html.fragment_fromstring(body, create_parent=True)
    for node in root.xpath('.//nav|.//summary|.//button|.//aside|.//details[@class="onpage paper"]'):
        node.drop_tree()

    def plain(el):
        return " ".join(el.text_content().split())

    name = title
    text = []
    where = url
    for el in root.xpath('.//h2|.//h3|.//h4|.//p|.//pre|.//li|.//tr|.//code[@class="signature"]'):
        if el.tag in ("h2", "h3", "h4") and el.get("id"):
            if text:
                yield [name, where, " ".join(text)]
            elif url.startswith("/docs/") and where != url:
                # A section can lead straight into its first worked example.
                yield [name, where, plain(el)]
            name = el.getparent().get("data-symbol") or title + " · " + plain(el)
            where = url + "#" + el.get("id")
            text = []
        elif el.get("class") == "signature" and el.get("id"):
            yield [plain(el).split(" =")[0], url + "#" + el.get("id"), plain(el)]
        elif el.tag not in ("h2", "h3", "h4"):
            text.append(plain(el))
    if text:
        yield [name, where, " ".join(text)]


def build(refresh):
    subprocess.run([sys.executable, BASE / "catalog.py", "--verify-inputs"], check=True)
    # Fetch release information before replacing a working local build.
    items = project.releases(refresh)
    if OUT.exists():
        shutil.rmtree(OUT)
    shutil.copytree(BASE / "assets", OUT / "assets")
    for name in ["_headers", "robots.txt"]:
        shutil.copyfile(BASE / name, OUT / name)
    if (BASE / "_redirects").is_file():
        shutil.copyfile(BASE / "_redirects", OUT / "_redirects")
    archived = BASE / ".snapshots"
    if archived.exists():
        for version in sorted(archived.iterdir(), reverse=True):
            if not re.fullmatch(r"\d+\.\d+\.\d+", version.name) or version.name == VERSION:
                continue
            VERSIONS.append(version.name)
            for kind in ["docs", "stdlib"]:
                target = OUT / kind / version.name
                shutil.copytree(version / kind, target)
                for path in target.rglob("*.html"):
                    # Older manuals retain permanent URLs but leave indexing to the current edition.
                    path.write_text(
                        path.read_text().replace(
                            "<head>", '<head><meta name="robots" content="noindex">', 1
                        )
                    )
            shutil.copyfile(version / "search.json", OUT / f"search-{version.name}.json")
    examples.samples()
    overview.home()
    overview.why()
    manual.guide()
    project.project(items)
    search_data = []
    sitemap = []
    for url, fields in PAGES.items():
        dest = OUT / url[1:]
        if url.endswith("/"):
            dest = dest / "index.html"
        dest.parent.mkdir(exist_ok=True, parents=True)
        dest.write_text(render(url, *fields))
        if url in ["/404.html", "/search/"]:
            continue
        sitemap.append(f"<url><loc>{DOMAIN}{url}</loc></url>")
        search_data.extend(search(url, fields[0], fields[2]))
    (OUT / f"search-{VERSION}.json").write_text(
        json.dumps(search_data, ensure_ascii=False, separators=(",", ":"))
    )
    (OUT / "sitemap.xml").write_text(
        '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">' + "\n".join(sitemap) + "</urlset>"
    )
    print(f"{len(PAGES)} pages · {len(search_data)} search entries · {len(CATALOG)} registry records")


if __name__ == "__main__":
    options = argparse.ArgumentParser()
    options.add_argument("--refresh", action="store_true")
    build(options.parse_args().refresh)
