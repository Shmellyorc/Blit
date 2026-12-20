"""Shared static templates and Blit source formatting."""

import json
import re
from hashlib import sha256
from html import escape as esc
from pathlib import Path

import markdown

BASE = Path(__file__).resolve().parent
ROOT = BASE.parent
DATA = BASE / "content"
OUT = BASE / "dist"
SCRIPT_HASH = sha256((BASE / "assets/site.js").read_bytes()).hexdigest()[:12]
STYLE_HASH = sha256((BASE / "assets/style.css").read_bytes()).hexdigest()[:12]
SDK_VERSION = re.search(r"project\(Blit VERSION ([\d.]+)", (ROOT / "CMakeLists.txt").read_text())[1]
# Publish unreleased language changes alongside the archived stable manuals.
VERSION = "next" if SDK_VERSION in ("0.2.0", "0.2.1") else SDK_VERSION
DOC = f"/docs/{VERSION}/"
LIB = f"/stdlib/{VERSION}/"
DOMAIN = "https://blit-lang.com"
GIT = "https://github.com/Shmellyorc/Blit"
NAV = {
    "/": "Home",
    "/why-blit/": "Why Blit",
    "/docs/": "Docs",
    "/stdlib/": "Stdlib",
    "/examples/": "Examples",
    "/downloads/": "Downloads",
    "/showcase/": "Showcase",
    "/partners/": "Partners",
    GIT: "GitHub",
}
FOOT = {
    "/community/": "Community",
    "/contributing/": "Contributing",
    "/performance/": "Performance",
    "/changelog/": "Changelog",
    "/license/": "License",
    "/search/": "Search",
}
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
    return f'<svg class="icon" aria-hidden="true"><use href="/assets/icons.svg#{name}"/></svg>'


def link(url, label, cls=""):
    return f'<a href="{esc(url)}" class="{cls}">{label}</a>'


def button(url, label, secondary=False):
    return link(
        url, label + ("" if secondary else icon("arrow-right")), "btn outline" if secondary else "btn"
    )


def art(name):
    sizes = dict(
        lighthouse=(679, 388),
        ridge=(456, 262),
        books=(440, 172),
        toolbox=(445, 141),
        headland=(400, 132),
        gamepad=(800, 400),
        peaks=(455, 298),
    )
    w, h = sizes[name]
    return f'<img class="art {name}" src="/assets/{name}.webp" alt="" width="{w}" height="{h}" fetchpriority="high">'


def banner(title, sub, picture):
    return f'<section class="banner {picture}-banner">{art(picture)}<h1>{title}</h1><p class="slash">{sub}</p></section>'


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
    <button type="button" class="copy" aria-label="Copy {esc(filename)}" title="Copy code" hidden><span aria-live="polite"></span>•••</button></div>
    <pre tabindex="0" aria-label="{esc(lang)} source"><code>{body}</code></pre></div>'''


def md(source):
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


def version_links(section):
    return "".join(
        link(("/stdlib/" if section == "/stdlib/" else "/docs/") + v + "/", f"{version_label(v)} documentation")
        for v in VERSIONS
    )


def render(url, title, description, body, section, picture, cls, stable=None):
    nav = "".join(
        f'<a href="{href}"' + (' aria-current="page"' if section == href else "") + ">" + label + "</a>"
        for href, label in NAV.items()
    )
    footer = "".join(link(href, label) for href, label in FOOT.items())
    canon = DOMAIN + url
    meta = esc(description)
    # Reuse the brand card on pages without a matching section illustration.
    card = picture if section in ("/why-blit/", "/downloads/", "/docs/", "/stdlib/", "/examples/") else "lighthouse"
    share_image = f"{DOMAIN}/assets/share-{card}.jpg"
    share_alt = {
        "lighthouse": "Blit 2D game engine and toolkit",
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
        if stable:
            schema["about"]["softwareVersion"] = stable["tag_name"].removeprefix("v")
            schema["about"]["downloadUrl"] = DOMAIN + "/downloads/"
    if article and url != section:
        schema["headline"] = title
        schema["mainEntityOfPage"] = {"@type": "WebPage", "@id": canon}
        schema["mainEntityOfPage"]["breadcrumb"] = {
            "@type": "BreadcrumbList",
            "itemListElement": [
                {"@type": "ListItem", "name": n, "position": i, "item": DOMAIN + u}
                for i, (n, u) in enumerate([("Blit", "/"), (NAV[section], section), (title, url)], 1)
            ],
        }
    versions = version_links(section)
    selected = VERSION if section in ("/docs/", "/stdlib/") else VERSIONS[0]
    index = "" if url not in ["/404.html", "/search/"] else '<meta name="robots" content="noindex">'
    full = esc(title if re.search(r"\bBlit\b", title) else title + " · Blit")
    return f'''<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>{full}</title><meta name="description" content="{meta}">{index}
<link rel="canonical" href="{canon}"><meta name="theme-color" content="#101113">
<meta property="og:title" content="{full}"><meta property="og:url" content="{canon}">
<meta property="og:description" content="{meta}"><meta property="og:type" content="{"article" if article else "website"}">
<meta property="og:site_name" content="Blit"><meta property="og:image" content="{share_image}">
<meta property="og:image:type" content="image/jpeg"><meta property="og:image:alt" content="{share_alt}">
<meta property="og:image:width" content="1200"><meta property="og:image:height" content="630">
<meta name="twitter:card" content="summary_large_image"><meta name="twitter:image" content="{share_image}">
<meta name="twitter:image:alt" content="{share_alt}"><meta name="twitter:title" content="{full}">
<meta name="twitter:description" content="{meta}">
<script type="application/ld+json">{json.dumps(schema)}</script>
<link rel="icon" href="/assets/mark.svg"><link rel="preload" href="/assets/serif-italic.woff2" as="font" type="font/woff2" crossorigin>
<link rel="preload" href="/assets/serif.woff2" as="font" type="font/woff2" crossorigin>
<link rel="stylesheet" href="/assets/style.css?v={STYLE_HASH}"><script src="/assets/site.js?v={SCRIPT_HASH}" defer></script></head>
<body data-version="{VERSION}"><a class="skip" href="#main">Skip to content</a>
<header><a class="brand" href="/" aria-label="Blit home">Blit</a>
<nav aria-label="Primary">{nav}</nav>
<details class="mobile"><summary>{icon("menu")} Menu</summary><nav aria-label="Mobile">{nav}{link("/search/", "Search")}</nav></details>
<details class="versions"><summary>{version_label(selected)}</summary><div>{versions}{link("/changelog/", "Release history")}{link("/downloads/", "Downloads")}</div></details></header>
<main id="main" class="{cls}">{body}</main>
<footer><a class="brand" href="/">Blit</a><nav aria-label="Resources">{footer}</nav></footer>
<dialog aria-label="Search Blit"><form method="dialog"><button aria-label="Close search">×</button></form>
<label>Search Blit <input type="search" autocomplete="off" placeholder="Function, topic or diagnostic"></label>
<p role="status"></p><div class="results"></div></dialog></body></html>'''
