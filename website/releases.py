"""Published SDK records and the static download controls."""

import hashlib
import json
import re
import time
from html import escape as esc
from urllib.error import URLError
from urllib.request import Request, urlopen

from ui import DATA, DOC, GIT, VERSIONS, icon, link

API = "https://api.github.com/repos/Shmellyorc/Blit/releases"
PLATFORMS = {"windows": "Windows", "linux": "Linux", "macos": "macOS"}
CPUS = {"x64": "x64", "arm64": "ARM64", "universal": "Universal"}
SDK = re.compile(r"blit-(windows|linux|macos)-(x64|arm64|universal)-sdk\.tar\.gz")


def fetch(url, head=False):
    for attempt in range(3):
        try:
            with urlopen(Request(url, method="HEAD" if head else "GET"), timeout=30) as response:
                return response.headers if head else response.read()
        except (URLError, TimeoutError):
            if attempt == 2:
                raise
            time.sleep(2**attempt)


def checked_release(row):
    tag = row["tag_name"]
    if not re.fullmatch(r"v?\d+\.\d+\.\d+(?:[-+][\w.-]+)?", tag):
        raise ValueError(f"Unsupported release tag {tag}")
    if row["html_url"] != f"{GIT}/releases/tag/{tag}":
        raise ValueError("Unexpected release URL")
    record = {key: row[key] for key in ("tag_name", "published_at", "prerelease", "html_url", "body")}
    assets = {}
    for asset in row["assets"]:
        if asset["state"] != "uploaded":
            continue
        name = asset["name"]
        url = asset["browser_download_url"]
        if not re.fullmatch(r"[\w.-]+", name) or url != f"{GIT}/releases/download/{tag}/{name}":
            raise ValueError(f"Unexpected asset URL for {name}")
        if not re.fullmatch(r"sha256:[0-9a-f]{64}", asset.get("digest") or ""):
            raise ValueError(f"No GitHub SHA-256 for {name}")
        headers = fetch(url, head=True)
        if not asset["size"] or int(headers.get("Content-Length", asset["size"])) != asset["size"]:
            raise ValueError(f"Release size mismatch for {name}")
        assets[name] = {key: asset[key] for key in ("name", "browser_download_url", "size", "digest")}
    if any(SDK.fullmatch(name) for name in assets):
        manifest = assets["SHA256SUMS"]
        data = fetch(manifest["browser_download_url"])
        if "sha256:" + hashlib.sha256(data).hexdigest() != manifest["digest"]:
            raise ValueError("Invalid SHA256SUMS download")
        lines = set(data.decode().splitlines())
        for name, item in assets.items():
            if name != "SHA256SUMS" and item["digest"][7:] + "  " + name not in lines:
                raise ValueError(f"Checksum mismatch for {name}")
    record["assets"] = list(assets.values())
    return record


def releases(refresh):
    cache = DATA / "releases.json"
    if not refresh:
        return json.loads(cache.read_text())
    items = []
    num = 1
    while True:
        rows = json.loads(fetch(f"{API}?per_page=100&page={num}"))
        items.extend(checked_release(row) for row in rows if not row["draft"])
        if len(rows) < 100:
            break
        num += 1
    if any(not r["prerelease"] for r in items):
        tag = json.loads(fetch(API + "/latest"))["tag_name"]
        if not any(r["tag_name"] == tag and not r["prerelease"] for r in items):
            raise ValueError("GitHub release list has not caught up to the latest stable tag")
        items.sort(key=lambda r: (r["tag_name"] == tag, r["published_at"]), reverse=True)
    cache.write_text(json.dumps(items, indent=2) + "\n")
    return items


def packages(items):
    stable = next((r for r in items if not r["prerelease"]), None)
    targets = {}
    for item in stable["assets"] if stable else []:
        match = SDK.fullmatch(item["name"])
        if match:
            platform, cpu = match.groups()
            targets.setdefault(platform, {})[cpu] = item
    return stable, targets


def home_download(items):
    _, targets = packages(items)
    urls = {os: {cpu: a["browser_download_url"] for cpu, a in files.items()} for os, files in targets.items()}
    return f'<a class="btn" href="/downloads/" data-download="{esc(json.dumps(urls))}"><span>Download Blit</span>{icon("arrow-down")}</a>'


def platforms(items):
    latest, targets = packages(items)
    cards = ""
    for os, label in PLATFORMS.items():
        files = targets.get(os, {})
        if latest and not files:
            continue
        w, h = {"windows": (50, 43), "linux": (48, 48), "macos": (49, 50)}[os]
        actions = ""
        for cpu, title in CPUS.items():
            if cpu not in files:
                continue
            a = files[cpu]
            actions += f"""<a class="btn" data-cpu="{cpu}" href="{esc(a["browser_download_url"])}"
            aria-label="Download Blit for {label} {title}">{title} ↓ <small>{a["size"] / 1048576:.1f} MiB</small></a>"""
        if "universal" in files:
            actions += "<p>Intel + Apple Silicon</p>"
        if not actions:
            actions = link("#source", "Build from source", "btn")
        guide = DOC + "publishing/runtime-targets/#" + os
        cards += f"""<section id="{os}" class="platform"><img src="/assets/{os}.webp" width="{w}" height="{h}" alt="">
        <h2>{label}</h2>{actions}{link(guide, "Platform guide")}</section>"""
    tag = latest["tag_name"] if latest else "Source"
    status = (
        "Stable release<br>" + latest["published_at"][:10]
        if latest
        else "No stable SDK release on GitHub yet."
    )
    url = latest["html_url"] if latest else GIT + "/releases"
    extras = {a["name"]: a["browser_download_url"] for a in latest["assets"]} if latest else {}
    panel = f"""<aside class="paper"><h2>{esc(tag)}</h2><p>{status}</p>
    {link(url, icon("github") + " GitHub ↗")}{link(extras.get("INSTALL.md", "/docs/#installation"), icon("file-text") + " Installation")}
    {link(extras["SHA256SUMS"], icon("file-text") + " SHA-256") if "SHA256SUMS" in extras else ""}
    {link(extras["blit-vscode.vsix"], icon("folder") + " VS Code extension") if "blit-vscode.vsix" in extras else ""}
    {link("/changelog/", "Version history")}</aside>"""
    return '<div class="platforms">' + cards + panel + "</div>"


def note_text(text):
    # Release notes are data. Render only code spans and HTTPS links.
    text = re.sub(r"`([^`]+)`", r"<code>\1</code>", esc(text))
    return re.sub(r"\[([^\]<>]+)\]\((https://[\w./#-]+)\)", r'<a href="\2">\1</a>', text)


def release_notes(items):
    result = ""
    for r in items:
        tag = r["tag_name"]
        version = tag.removeprefix("v")
        label = "Prerelease" if r["prerelease"] else "Stable"
        result += f"""<section class="release ruled"><h2>{link(r["html_url"], esc(tag))} · {label}</h2>
        <time>{esc(r["published_at"][:10])}</time>"""
        if version in VERSIONS:
            result += " · " + link("/docs/" + version + "/", "Documentation for " + esc(tag))
        if r["assets"]:
            result += '<details class="files"><summary>Files, sizes and SHA-256 checksums</summary>'
            for a in r["assets"]:
                result += f"""<p>{link(a["browser_download_url"], esc(a["name"]))} · {a["size"]:,} bytes
                    <br><code>{esc(a["digest"][7:])}</code></p>"""
            result += "</details>"
        result += '<div class="changes">'
        for section in re.split(r"(?m)^## ", r["body"] or ""):
            title, _, body = section.strip().partition("\n")
            if not body:
                result += "<p>" + note_text(title) + "</p>"
                continue
            lines = "".join(
                "<li>" + note_text(line.removeprefix("- ")) + "</li>"
                for line in body.splitlines()
                if line.strip()
            )
            result += f"<div><h3>{note_text(title)}</h3><ul>{lines}</ul></div>"
        result += "</div></section>"
    return result
