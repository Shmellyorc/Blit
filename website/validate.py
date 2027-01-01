"""Release gate for generated files. No remote requests required."""

import csv
import json
import os
import re
from collections import Counter, defaultdict
from urllib.parse import unquote, urljoin, urlsplit
from urllib.robotparser import RobotFileParser

from lxml import etree, html

from examples import WEB_FILES
from manual import DIAGS, signature
from releases import packages, releases
from ui import (
    BASE, CATALOG, DOC, DOMAIN, LIB, OUT, PUBLISHED_VERSION, RELEASE_PENDING, ROOT,
    SITE_VERSION, SYMBOLS, VERSION, sym, version_label,
)


def check_metadata(doc, url, schema):
    def meta(name):
        value, = doc.xpath("//head/meta[@name=$key or @property=$key]/@content", key=name)
        assert value.strip(), (url, name)
        return value

    title = doc.findtext("head/title")
    description = meta("description")
    assert "•••" not in description and ":=" not in description, url
    assert meta("og:title") == meta("twitter:title") == title, url
    assert meta("og:description") == meta("twitter:description") == schema["description"] == description, url
    assert meta("og:site_name") == "Blit" and meta("twitter:card") == "summary_large_image", url
    assert meta("og:image") == meta("twitter:image") == schema["image"], url
    assert meta("og:image").startswith(DOMAIN + "/assets/"), url
    assert meta("og:image:alt") == meta("twitter:image:alt"), url
    assert (meta("og:image:width"), meta("og:image:height")) == ("1200", "630"), url
    if url == "/":
        assert schema["@type"] == "WebSite" and schema["name"] == "Blit", url
    if schema["@type"] == "TechArticle":
        parts = url.strip("/").split("/")
        if len(parts) > 1:
            page = schema["mainEntityOfPage"]
            assert page["@id"] == DOMAIN + url and page["@type"] == "WebPage", url
            trail = page["breadcrumb"]
            assert trail["@type"] == "BreadcrumbList", url
            items = trail["itemListElement"]
            assert [i["position"] for i in items] == [1, 2, 3], url
            assert [i["item"] for i in items] == [DOMAIN + "/", DOMAIN + "/" + parts[0] + "/", DOMAIN + url], url
            assert all(i["@type"] == "ListItem" and i["name"] for i in items), url
    levels = [int(el.tag[1]) for el in doc.xpath("//main//*[self::h1 or self::h2 or self::h3 or self::h4]")]
    assert levels[0] == 1 and all(b <= a + 1 for a, b in zip(levels, levels[1:])), url


def check_crawling(searchable):
    sitemap = etree.parse(OUT / "sitemap.xml").getroot()
    ns = "{http://www.sitemaps.org/schemas/sitemap/0.9}"
    assert sitemap.tag == ns + "urlset"
    locations = [item.findtext(ns + "loc") for item in sitemap]
    assert sorted(locations) == sorted(DOMAIN + url for url in searchable), "Sitemap mismatch"
    robots = RobotFileParser()
    robots.parse((OUT / "robots.txt").read_text().splitlines())
    assert robots.site_maps() == [DOMAIN + "/sitemap.xml"]
    # Crawlers must be able to fetch even the pages that carry a noindex directive.
    for bot in ("Googlebot", "Bingbot", "*"):
        for path in searchable | {"/404.html", "/search/", "/sitemap.xml", "/assets/style.css"}:
            assert robots.can_fetch(bot, DOMAIN + path), (bot, path)
    with (BASE / "cloudflare-redirects.csv").open(newline="") as config:
        assert list(csv.reader(config)) == [
            ["blit-lang.org/", DOMAIN + "/", "301", "TRUE", "FALSE", "TRUE", "TRUE"]
        ], "Check the host redirect and path/query preservation"


def check_deployment():
    config = json.loads((ROOT / "wrangler.jsonc").read_text())
    assert "main" not in config and config["previews"] == {}, "Expected static assets only"
    assets = config["assets"]
    assert (ROOT / assets["directory"]).resolve() == OUT
    assert "binding" not in assets and not assets.get("run_worker_first")
    assert assets["html_handling"] == "auto-trailing-slash"
    assert assets["not_found_handling"] == "404-page" and (OUT / "404.html").is_file()
    assert (BASE / "_headers").read_bytes() == (OUT / "_headers").read_bytes()
    redirects = OUT / "_redirects"
    rules = redirects.read_text().splitlines() if redirects.is_file() else []
    authored = BASE / "_redirects"
    if authored.is_file():
        original = authored.read_text().splitlines()
        assert rules[:len(original)] == original
        rules = rules[len(original):]
    if VERSION == "next":
        assert not rules
    else:
        assert set(rules) == {
            "/docs/next " + DOC + " 302", "/docs/next/* " + DOC + ":splat 302",
            "/stdlib/next " + LIB + " 302", "/stdlib/next/* " + LIB + ":splat 302",
        }
    for name in ("wrangler.jsonc", "cloudflare-redirects.csv", "_worker.js"):
        assert not (OUT / name).exists(), name


def check_downloads():
    home = html.parse(OUT / "index.html")
    downloads = html.parse(OUT / "downloads/index.html")
    stable, targets = packages(releases(False))
    assert home.xpath('//header//a[@href="/downloads/"]/@class') == ["btn header-download"]
    assert not home.xpath('//section[contains(@class, "hero")]//a[starts-with(@href, "/downloads/")]')
    assert home.xpath('//header//span[@class="sdk-release"]/text()') == (
        [version_label(SITE_VERSION)] if SITE_VERSION else []
    )
    about = json.loads(home.xpath('//script[@type="application/ld+json"]/text()')[0])["about"]
    assert about.get("softwareVersion") == SITE_VERSION
    if SITE_VERSION:
        assert f"Blit {SITE_VERSION}" in home.xpath('//section[contains(@class, "hero")]//p[@class="facts"]')[0].text_content()
    assert ("downloadUrl" in about) == bool(SITE_VERSION and SITE_VERSION == PUBLISHED_VERSION)
    if RELEASE_PENDING:
        message = f"Blit {VERSION} downloads will be available after publication."
        assert message in downloads.xpath("//main")[0].text_content()
    if stable:
        assert downloads.xpath('//div[@class="platforms"]/aside/h2/text()') == [stable["tag_name"]]
    expected = {(os, cpu): item["browser_download_url"] for os, files in targets.items()
                for cpu, item in files.items()}
    buttons = downloads.xpath("//a[@data-cpu]")
    actual = {(a.getparent().get("id"), a.get("data-cpu")): a.get("href") for a in buttons}
    assert len(buttons) == len(expected) and actual == expected, "SDK selection mismatch"
    listed = set(downloads.xpath('//details[@class="files"]//a/@href'))
    assert set(expected.values()) <= listed, "Missing SDK checksum entry"
    for url in expected.values():
        assert url.startswith("https://github.com/Shmellyorc/Blit/releases/download/"), url


def validate():
    check_deployment()
    check_downloads()
    enum_groups = {sym(mod, name.partition(".")[0]) for mod, name, kind, *_ in CATALOG if kind == "enum"}
    ids = {}
    links = defaultdict(set)
    counts = Counter()
    signatures = Counter()
    searchable = set()
    for file in OUT.rglob("*.html"):
        url = "/" + file.relative_to(OUT).as_posix().removesuffix("index.html")
        raw = file.read_text()
        assert not re.search(r"(?i)\b(?:lorem ipsum|todo|fixme)\b|docs/evidence/|/home/", raw), url
        for term in os.environ.get("WEBSITE_BLOCKED_TERMS", "").split(","):
            if term:
                assert term.casefold() not in raw.casefold(), url
        doc = html.fromstring(raw)
        if file.relative_to(OUT).parts[0] == "play":
            assert re.fullmatch(r"/play/[a-z0-9-]+/", url), url
            assert {p.name for p in file.parent.iterdir() if p.is_file()} == set(WEB_FILES), url
            assert doc.xpath('//canvas[@id="blit-canvas"]'), url
            ids[url] = set(doc.xpath("//@id"))
            links[url].update(src for src in doc.xpath("//@href|//@src") if src != "data:,")
            continue
        version = doc.xpath("//body/@data-version")[0]
        archive = version != VERSION
        if url == "/docs/" or (url.startswith(DOC) and url != DOC):
            assert len(doc.xpath("//article//pre")) >= 3, (url, "too few worked examples")
            assert not doc.xpath("//article//details//pre"), (url, "hidden code example")
        if url == "/stdlib/":
            directory = doc.xpath('//div[@class="module-directory"]/a/@href')
            assert Counter(directory) == Counter(LIB + module + "/" for module in {row[0] for row in CATALOG})
        ids[url] = set(doc.xpath("//@id"))
        assert len(ids[url]) == len(doc.xpath("//@id")), (
            url,
            "duplicate ids",
            [i for i, n in Counter(doc.xpath("//@id")).items() if n > 1],
        )
        for selector in ["//title/text()", '//meta[@name="description"]/@content']:
            value = doc.xpath(selector)
            assert len(value) == 1 and value[0].strip() and (archive or not counts[value[0]]), (
                url,
                value,
            )
            if not archive:
                counts[value[0]] += 1
        assert doc.xpath('//link[@rel="canonical"]/@href') == [DOMAIN + url], url
        assert doc.xpath('//meta[@property="og:url"]/@content') == [DOMAIN + url], url
        assert len(doc.xpath("//main//h1")) == 1 and doc.xpath("//nav") and doc.xpath("//footer"), url
        excluded = archive or url in {"/404.html", "/search/"}
        directives = doc.xpath('//head/meta[@name="robots" or @name="googlebot" or @name="bingbot"]/@content')
        assert directives == (["noindex"] if excluded else []), (url, directives)
        if not excluded:
            searchable.add(url)
        obj = json.loads(doc.xpath('//script[@type="application/ld+json"]/text()')[0])
        assert (
            obj["@context"] == "https://schema.org"
            and obj["@type"]
            and obj["name"]
            and obj["url"] == DOMAIN + url
        )
        if not archive:
            check_metadata(doc, url, obj)
        for img in doc.xpath("//img"):
            assert all(k in img.attrib for k in ["src", "alt", "width", "height"]), url
            assert int(img.get("width")) > 0 and int(img.get("height")) > 0
        for a in doc.xpath("//a"):
            assert a.text_content().strip() or a.xpath('.//img[@alt!=""]'), (url, a.attrib)
            assert not re.search(r"[←→↑↓↖↗↘↙⇐⇒⟵⟶➜➝➔➡⬅]", a.text_content()), (url, a.text_content())
        for dst in doc.xpath('//@href|//@src|//@srcset|//meta[@property="og:image"]/@content'):
            links[url].add(dst)
        for node in doc.xpath('//code[@class="signature"]'):
            if not archive:
                signatures[node.text_content()] += 1
        for entry in doc.xpath('//section[@class="entry"]'):
            if not archive:
                assert any(p.text_content().strip() for p in entry.xpath("./p")), (url, entry.get("data-symbol"))
                if entry.get("data-symbol") in enum_groups:
                    assert entry.xpath('./p[@class="enum-note"]'), (url, entry.get("data-symbol"))
    expected = Counter(signature(row) for row in CATALOG)
    assert signatures == expected, (expected - signatures, signatures - expected)
    diagnostic_codes = set(
        re.findall(r"\bBL\d{4}\b", " ".join(p.read_text() for p in (ROOT / "src").glob("*.[ch]")))
    )
    assert diagnostic_codes == DIAGS.keys()
    assert all(x.lower() in ids[DOC + "tools/diagnostics/"] for x in DIAGS)
    backends = DOC + "tools/execution-backends/"
    assert "dictionary-implementation-invariant" in ids[backends]
    assert DOC + "language/types-and-numbers/#dictionaries" in links[backends]
    assert DOC + "libraries/core/#dictionary-key-lifetimes" in links[backends]
    check_crawling(searchable)
    for version_file in OUT.glob("search-*.json"):
        links["index"].update(item[1] for item in json.loads(version_file.read_text()))
    entries = json.loads((OUT / f"search-{VERSION}.json").read_text())
    links["index"].update(item[1] for item in entries)
    links["symbols"].update(SYMBOLS.values())
    links["/assets/style.css"].update(
        re.findall(r"url\(([^)]+)\)", (OUT / "assets/style.css").read_text())
    )
    ids["/assets/icons.svg"] = set(etree.parse(OUT / "assets/icons.svg").xpath("//@id"))
    missing = set()
    edges = defaultdict(set)
    remote = set()
    for src, dests in links.items():
        for dst in dests:
            loc = urlsplit(urljoin(DOMAIN + ("/" if src in ["index", "symbols"] else src), dst))
            if loc.netloc != urlsplit(DOMAIN).netloc:
                assert loc.scheme == "https", (src, dst)
                remote.add(dst)
                continue
            path = unquote(loc.path)
            if path not in ids and not (OUT / path.lstrip("/")).is_file():
                missing.add((src, dst))
            if loc.fragment and unquote(loc.fragment) not in ids.get(path, ()):
                missing.add((src, dst))
            edges[src].add(path)
    if missing:
        for pair in sorted(missing)[:20]:
            print("Broken:", *pair)
        raise AssertionError(f"{len(missing)} broken links")
    seen = set()
    stack = ["/"]
    while stack:
        key = stack.pop()
        if key not in seen:
            seen.add(key)
            stack.extend(edges[key] - seen)
    assert not searchable - seen, searchable - seen
    print(
        f"{len(searchable)} indexable pages, {sum(map(len, links.values()))} references, {len(entries)} search entries, {len(remote)} distinct external URLs"
    )
    print(
        f"{sum(expected.values())} signatures and values matched, {len(SYMBOLS)} unique symbols, {len(DIAGS)} diagnostic codes"
    )
    return remote


if __name__ == "__main__":
    validate()
