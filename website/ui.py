"""Shared static templates and Blit source formatting."""

import json
import re
from hashlib import sha256
from html import escape as esc
from pathlib import Path
from xml.etree import ElementTree

import markdown

BASE = Path(__file__).resolve().parent
ROOT = BASE.parent
DATA = BASE / "content"
OUT = BASE / "dist"
SCRIPT_HASH = sha256((BASE / "assets/site.js").read_bytes()).hexdigest()[:12]
STYLE_HASH = sha256((BASE / "assets/style.css").read_bytes()).hexdigest()[:12]
DOWNLOAD_ICON = ElementTree.parse(BASE / "assets/icons.svg").find("{*}symbol[@id='download']")
FAVICON_LINK = '<link rel="icon" type="image/svg+xml" href="/assets/favicon.svg">'
SDK_VERSION = re.search(r"project\(Blit VERSION ([\d.]+)", (ROOT / "CMakeLists.txt").read_text())[1]
# This SDK has qualified for a stable manual ahead of public release.
QUALIFIED_VERSION = "0.3.1"
PUBLISHED_VERSION = next((row["tag_name"].removeprefix("v")
                          for row in json.loads((DATA / "releases.json").read_text())
                          if not row["prerelease"]), None)
VERSION = SDK_VERSION if SDK_VERSION in (QUALIFIED_VERSION, PUBLISHED_VERSION) else "next"
SITE_VERSION = PUBLISHED_VERSION if VERSION == "next" else VERSION
RELEASE_PENDING = VERSION != "next" and VERSION != PUBLISHED_VERSION
SDK_NAME = f"Blit {SDK_VERSION} development SDK" if VERSION == "next" else f"Blit {VERSION} SDK"
DOC = f"/docs/{VERSION}/"
LIB = f"/stdlib/{VERSION}/"
DOMAIN = "https://blit-lang.com"
GIT = "https://github.com/Shmellyorc/Blit"
SECTION_TITLES = {"/docs/": "Docs", "/stdlib/": "Standard library", "/examples/": "Examples"}
PRIMARY = {
    "/": ("Home", {"/examples/": "Examples", "/showcase/": "Showcase"}),
    "/why-blit/": ("Why Blit", {"/why-blit/": "Overview", "/performance/": "Performance"}),
    "/docs/": ("Docs", {"/docs/": "Guides", "/stdlib/": "Stdlib", "/docs/types/": "Built-in types",
                       "/search/": "Search"}),
    "/tools/": ("Tools", {"/tools/": "Overview", "/tools/texture-font-editor/": "Texture Font Editor", "/tools/debugger/": "Debugger",
                          "/tools/profiler/": "Profiler", "/tools/formatter/": "Formatter", "/tools/blitls/": "BlitLS",
                          "/tools/editors/": "Editors", "/tools/publishing/": "Publishing"}),
    "/community/": ("Community", {"/community/": "Community", "/contributing/": "Contributing",
                                  "/partners/": "Partners", "/changelog/": "Release history", "/license/": "License",
                                  GIT: "GitHub"}),
}
FOOT = {
    "/community/": "Community",
    "/contributing/": "Contributing",
    "/performance/": "Performance",
    "/changelog/": "Changelog",
    "/license/": "License",
    "/search/": "Search",
}
BUILTIN_GUIDES = ("vec2", "rect", "color", "ninepatch")
CATALOG = [row.split("\t") for row in (DATA / "catalog.tsv").read_text().splitlines()]
SYMBOLS = {}
PAGES = {}
VERSIONS = [VERSION]


def slug(name):
    return re.sub("[^a-z0-9]+", "-", name.lower()).strip("-")


def sym(module, name):
    return name if module == "core" else module + "." + name


for module, name, *_ in CATALOG:
    SYMBOLS[sym(module, name)] = LIB + module + "/#" + slug(name)


def icon(name):
    if name == "bolt":
        return '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true"><path d="M10 2h9l-6 8h7L6 23l4-10H4z"/></svg>'
    if name == "download":
        view_box = DOWNLOAD_ICON.attrib["viewBox"]
        path = DOWNLOAD_ICON.find("{*}path").attrib["d"]
        return f'<svg class="icon" viewBox="{view_box}" aria-hidden="true"><path d="{path}"/></svg>'
    return f'<svg class="icon" aria-hidden="true"><use href="/assets/icons.svg#{name}"/></svg>'


def link(url, label, cls=""):
    return f'<a href="{esc(url)}" class="{cls}">{label}</a>'


def turn_link(url, title, previous=False):
    arrow = icon("arrow-left" if previous else "arrow-right")
    label = esc(title)
    return link(url, arrow + label if previous else label + arrow)


def button(url, label, secondary=False):
    return link(
        url, label + ("" if secondary else icon("arrow-right")), "btn outline" if secondary else "btn"
    )


def coastal_hero(title, intro, extra=""):
    return f"""<section class="hero coastal-hero">
    <img class="art beacon" src="/assets/beacon.webp" alt="" width="2041" height="770" fetchpriority="high">
    <h1>{title}</h1>
    <p class="intro">{intro}</p>
    {extra}</section>"""


def banner(title, sub):
    return f'<section class="banner"><h1>{title}</h1><p class="slash">{sub}</p></section>'


grammar = json.loads(next((ROOT / "editors/vscode/syntaxes").glob("*.json")).read_text())
tokens = {"comment": grammar["repository"]["comments"]["match"], "string": r'"(?:\\.|[^"\\])*"'}
for i, rule in enumerate(grammar["patterns"]):
    if "match" in rule:
        tokens[rule["name"].split(".")[0] + str(i)] = rule["match"]
tokens["word"] = r"[a-zA-Z_]\w*(?:\.\w+)*"
matcher = re.compile("|".join(f"(?P<{k}>{v})" for k, v in tokens.items()))
concepts = {
    "for": "functions-and-control-flow",
    "fn": "functions-and-control-flow",
    "defer": "errors#deferred-cleanup",
    "await": "errors#cooperative-execution",
    "signal": "errors#signals",
    "import": "imports-and-exports",
    "export": "imports-and-exports#export-a-function-and-values",
    "array": "types-and-numbers#arrays-and-ownership",
    "dict": "types-and-numbers#dictionaries",
    "enum": "types-and-numbers#enums",
}


def highlight(line):
    output, pos = "", 0
    for token in matcher.finditer(line):
        output += esc(line[pos : token.start()])
        pos = token.end()
        word = token.group()
        kind = token.lastgroup.rstrip("0123456789")
        label = esc(word)
        if kind == "string":
            parts = re.split(r"(?<!\\)(\{[^{}]*\})", word)
            label = "".join(
                "{" + highlight(part[1:-1]) + "}" if i % 2 else esc(part) for i, part in enumerate(parts)
            )
        if word in SYMBOLS and ("." in word or line[pos:].startswith("(")):
            label = link(SYMBOLS[word], label)
            kind = "call"
        elif word in BUILTIN_GUIDES and kind != "comment":
            label = link(f"/docs/types/{word}/", label)
        elif word in concepts:
            label = link(
                DOC
                + "language/"
                + concepts[word].replace("#", "/#")
                + ("" if "#" in concepts[word] else "/"),
                label,
            )
        elif word in modules and line[: token.start()].strip() == "import":
            label = link(LIB + word + "/", label)
            kind = "call"
        elif kind == "word" and line[pos:].startswith("("):
            kind = "call"
        elif (
            kind == "word"
            and line[pos:].lstrip().startswith(":")
            and not line[pos:].lstrip().startswith(":=")
        ):
            kind = "param"
        elif kind.startswith("constant") and word not in ("nil", "true", "false"):
            kind = "number"
        if kind == "word" and word.split(".")[-1].isupper():
            kind = "constant"
        if kind == "word":
            output += label
        else:
            output += f'<span class="{kind}">{label}</span>'
    return output + esc(line[pos:])


modules = {row[0] for row in CATALOG}


def code(source, filename="main.bl", lang="blit"):
    lines = source.rstrip().split("\n")
    body = "\n".join(
        '<span class="line">' + (highlight(x) if lang == "blit" else esc(x)) + "</span>" for x in lines
    )
    return f'''<div class="listing"><div class="bar">{esc(filename)}
    <button type="button" class="copy" aria-label="Copy {esc(filename)}" title="Copy code" hidden><span aria-live="polite"></span>{icon("copy")}</button></div>
    <pre tabindex="0" aria-label="{esc(lang)} source"><code>{body}</code></pre></div>'''


def md(source):
    source = source.replace("{{sdk}}", SDK_NAME).replace("/docs/next/", DOC).replace("/stdlib/next/", LIB)

    def block(m):
        lang = m[1] or "text"
        label = m[2] or {"blit": "Blit", "sh": "Terminal", "bash": "Terminal"}.get(lang, lang)
        return "\n\n" + code(m[3], label, lang) + "\n\n"

    source = re.sub(r"^```(\w*)(?: ([\w.-]+))?\n(.*?)^```[ \t]*$", block, source, flags=re.S | re.M)
    return markdown.markdown(source, extensions=["tables", "sane_lists", "toc", "md_in_html"])


def page(url, title, description, body, section=None, picture="lighthouse", cls=""):
    if url in PAGES:
        raise ValueError(url)
    PAGES[url] = (title, description, body, section or url, picture, cls)


def version_label(version):
    return "Development" if version == "next" else f"v{version}"


def navigation_link(href, label, url, active=False, name=None):
    current = ' aria-current="page"' if href == url else ' aria-current="true"' if active else ""
    accessible = f' aria-label="{esc(name)}"' if name else ""
    return f'<a href="{esc(href)}"{current}{accessible}>{esc(label)}</a>'


def edition_links(section, url):
    edition = url.removeprefix(section).partition("/")[0] or VERSION
    choices = "".join(
        navigation_link(section + version + "/", version_label(version), url, version == edition,
                        version_label(version) + " documentation")
        for version in VERSIONS
    )
    return f'<div class="edition-links" role="group" aria-label="Documentation version">{choices}</div>'


def site_header(url, section):
    group = next((href for href, (_, sections) in PRIMARY.items() if section in sections), "/")
    category, sections = PRIMARY[group]
    primary = "".join(navigation_link(href, label, url, href == group) for href, (label, _) in PRIMARY.items())
    context = "".join(navigation_link(href, label, url, href == section) for href, label in sections.items())

    release = f'<span class="sdk-release">{version_label(SITE_VERSION)}</span>' if SITE_VERSION else ""
    action = link("/downloads/", icon("download") + "Download", "btn header-download")
    return f'''<header class="site-header">
<a class="brand" href="/" aria-label="Blit home">Blit</a>
<nav class="primary-nav" aria-label="Primary">{primary}</nav>
<div class="download-slot">{release}{action}</div>
<nav class="context-nav" aria-label="{esc(category)} sections">{context}</nav>
</header>'''


def render(url, title, description, body, section, picture, cls):
    footer = "".join(link(href, label) for href, label in FOOT.items())
    theme = ' class="dark"' if section == "/" or section in PRIMARY["/"][1] else ""
    canon = DOMAIN + url
    meta = esc(description)
    # Reuse the brand card on pages without a matching section illustration.
    card = picture if section in ("/why-blit/", "/downloads/", "/docs/", "/stdlib/", "/examples/") else "lighthouse"
    share_image = f"{DOMAIN}/assets/share-{card}.jpg"
    share_alt = {
        "lighthouse": "Blit code-first 2D game framework",
        "books": "Blit documentation",
        "toolbox": "Blit standard library",
        "ridge": "Why Blit",
        "gamepad": "Blit examples",
        "headland": "Blit downloads",
    }[card]
    article = section in ["/docs/", "/stdlib/", "/examples/"]
    schema = {
        "@context": "https://schema.org",
        "@type": "WebSite" if url == "/" else "TechArticle" if article else "WebPage",
        "name": "Blit" if url == "/" else title,
        "image": share_image,
        "description": description,
        "url": canon,
    }
    if url == "/":
        schema["about"] = {
            "@type": "SoftwareApplication",
            "name": "Blit",
            "applicationCategory": "DeveloperApplication",
            "operatingSystem": "Windows, Linux, macOS",
        }
        if SITE_VERSION:
            schema["about"]["softwareVersion"] = SITE_VERSION
        if SITE_VERSION and SITE_VERSION == PUBLISHED_VERSION:
            schema["about"]["downloadUrl"] = DOMAIN + "/downloads/"
    if article and url != section:
        schema["headline"] = title
        schema["mainEntityOfPage"] = {"@type": "WebPage", "@id": canon}
        schema["mainEntityOfPage"]["breadcrumb"] = {
            "@type": "BreadcrumbList",
            "itemListElement": [
                {"@type": "ListItem", "name": n, "position": i, "item": DOMAIN + u}
                for i, (n, u) in enumerate([("Blit", "/"), (SECTION_TITLES[section], section), (title, url)], 1)
            ],
        }
    index = "" if url not in ["/404.html", "/search/"] else '<meta name="robots" content="noindex">'
    full = esc(title if re.search(r"\bBlit\b", title) else title + " · Blit")
    return f'''<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>{full}</title><meta name="description" content="{meta}">{index}
<link rel="canonical" href="{canon}"><meta name="theme-color" content="#101625">
<meta property="og:title" content="{full}"><meta property="og:url" content="{canon}">
<meta property="og:description" content="{meta}"><meta property="og:type" content="{"article" if article else "website"}">
<meta property="og:site_name" content="Blit"><meta property="og:image" content="{share_image}">
<meta property="og:image:type" content="image/jpeg"><meta property="og:image:alt" content="{share_alt}">
<meta property="og:image:width" content="1200"><meta property="og:image:height" content="630">
<meta name="twitter:card" content="summary_large_image"><meta name="twitter:image" content="{share_image}">
<meta name="twitter:image:alt" content="{share_alt}"><meta name="twitter:title" content="{full}">
<meta name="twitter:description" content="{meta}">
<script type="application/ld+json">{json.dumps(schema)}</script>
{FAVICON_LINK}<link rel="preload" href="/assets/serif-italic.woff2" as="font" type="font/woff2" crossorigin>
<link rel="preload" href="/assets/serif.woff2" as="font" type="font/woff2" crossorigin>
<link rel="stylesheet" href="/assets/style.css?v={STYLE_HASH}"><script src="/assets/site.js?v={SCRIPT_HASH}" defer></script></head>
<body data-version="{VERSION}"{theme}><a class="skip" href="#main">Skip to content</a>
{site_header(url, section)}
<main id="main" class="{cls}">{body}</main>
<footer><a class="brand" href="/">Blit</a><nav aria-label="Resources">{footer}</nav></footer>
<dialog aria-label="Search Blit"><form method="dialog"><button aria-label="Close search">×</button></form>
<label>Search Blit <input type="search" autocomplete="off" placeholder="Function, topic or diagnostic"></label>
<p role="status"></p><div class="results"></div></dialog></body></html>'''
