"""Generate the complete site, including local search data."""

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

from lxml import html

import examples
import manual
import overview
import project
import releases
import snapshot
import workflow
from ui import (
    BASE,
    CATALOG,
    DOC,
    DOMAIN,
    LIB,
    OUT,
    PAGES,
    VERSION,
    render,
)


def search(url, title, body):
    root = html.fragment_fromstring(body, create_parent=True)
    for node in root.xpath('.//nav|.//summary|.//button|.//aside|.//details[@class="onpage paper"]'):
        node.drop_tree()

    def plain(el):
        return " ".join(el.text_content().split())

    for fold in root.xpath('.//div[@data-reference]'):
        label = fold.get("data-reference")
        name = label if label.startswith(title + " ") else title + " · " + label
        yield [name, url + "#" + fold.get("id"), plain(fold)]
        fold.drop_tree()

    name = title
    text = []
    where = url
    for el in root.xpath('.//h1[@id]|.//h2|.//h3|.//h4|.//p|.//pre|.//li|.//tr|.//code[@class="signature"]'):
        if el.tag in ("h1", "h2", "h3", "h4") and el.get("id"):
            if text:
                yield [name, where, " ".join(text)]
            elif url.startswith("/docs/") and (where != url or el.tag == "h1"):
                # A section can lead straight into its first worked example.
                yield [name, where, plain(el)]
            name = el.getparent().get("data-symbol") or title + " · " + plain(el)
            where = url + "#" + el.get("id")
            text = []
        elif el.get("class") == "signature" and el.get("id"):
            yield [plain(el).split(" =")[0], url + "#" + el.get("id"), plain(el)]
        elif el.tag not in ("h1", "h2", "h3", "h4"):
            text.append(plain(el))
    if text:
        yield [name, where, " ".join(text)]


def build(browser_games=None):
    subprocess.run([sys.executable, BASE / "catalog.py", "--verify-inputs"], check=True)
    # Load the edition data before replacing a working local build.
    items = releases.releases(False)
    if OUT.exists():
        shutil.rmtree(OUT)
    shutil.copytree(BASE / "assets", OUT / "assets")
    schema = BASE.parent / "schemas" / "blit.project.schema.json"
    shutil.copyfile(schema, OUT / schema.name)
    for name in ["_headers", "robots.txt"]:
        shutil.copyfile(BASE / name, OUT / name)
    redirects = BASE / "_redirects"
    rules = redirects.read_text().splitlines() if redirects.is_file() else []
    if VERSION != "next":
        # Keep links to the former development edition working until it has new content.
        rules.extend((f"/docs/next {DOC} 302", f"/stdlib/next {LIB} 302"))
        rules.extend((f"/docs/next/* {DOC}:splat 302", f"/stdlib/next/* {LIB}:splat 302"))
    if rules:
        (OUT / "_redirects").write_text("\n".join(rules) + "\n")
    snapshot.restore(items)
    examples.samples(browser_games)
    overview.home()
    overview.why()
    manual.guide()
    workflow.tools()
    workflow.types()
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
    options.add_argument("--browser-games", type=Path, help="Include published browser packages by example slug")
    args = options.parse_args()
    if args.browser_games is not None and not args.browser_games.is_dir():
        options.error("--browser-games requires a directory of published game packages")
    if args.refresh:
        # Reload the edition-dependent templates after fetching the published releases.
        releases.releases(True)
        command = [sys.executable, str(BASE / "build.py")]
        if args.browser_games is not None:
            command.extend(("--browser-games", str(args.browser_games)))
        subprocess.run(command, check=True)
    else:
        build(args.browser_games)
