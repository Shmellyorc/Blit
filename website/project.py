"""Build-time public release feed and project pages."""

import json
import urllib.request
from html import escape as esc

from ui import (
    DATA,
    DOC,
    GIT,
    LIB,
    ROOT,
    VERSIONS,
    banner,
    button,
    icon,
    link,
    md,
    page,
)


def releases(refresh):
    path = DATA / "releases.json"
    if not refresh:
        return json.loads(path.read_text())
    items = []
    num = 1
    while True:
        with urllib.request.urlopen(
            f"https://api.github.com/repos/Shmellyorc/Blit/releases?per_page=100&page={num}", timeout=20
        ) as res:
            data = json.load(res)
        for row in data:
            if row["draft"]:
                continue
            info = {k: row[k] for k in ("published_at", "tag_name", "prerelease", "html_url", "body")}
            info["assets"] = []
            for a in row["assets"]:
                if a["state"] != "uploaded":
                    continue
                if not a["browser_download_url"].startswith(GIT + "/releases/download/"):
                    raise ValueError(a["name"])
                req = urllib.request.Request(a["browser_download_url"], method="HEAD")
                with urllib.request.urlopen(req, timeout=30) as check:
                    if (
                        check.headers.get("Content-Length")
                        and int(check.headers["Content-Length"]) != a["size"]
                    ):
                        raise ValueError("Release size mismatch: " + a["name"])
                info["assets"].append(
                    {k: a.get(k) for k in ("name", "browser_download_url", "size", "digest")}
                )
            items.append(info)
        if len(data) < 100:
            break
        num += 1
    items.sort(key=lambda r: r["published_at"], reverse=True)
    path.write_text(json.dumps(items, indent=2) + "\n")
    return items


def downloads(items):
    url = GIT + "/releases"
    latest = next((r for r in items if not r["prerelease"]), None)
    hero = banner("Downloads", "Get Blit for your platform.", "headland")
    cards = ""
    for os, arch, w, h in [
        ("Windows", "x64 · ARM64", 50, 43),
        ("Linux", "x64 · ARM64", 48, 48),
        ("macOS", "Universal · Intel + Apple silicon", 49, 50),
    ]:
        name = os.lower()
        assets = (
            [
                a
                for a in latest["assets"]
                if name in a["name"].lower()
                and "sdk" in a["name"].lower()
                and a["name"].endswith((".tar.gz", ".zip", ".tar.xz", ".dmg"))
            ]
            if latest
            else []
        )
        if assets:
            arch = " · ".join(
                dict.fromkeys(
                    a.upper() if a == "arm64" else a
                    for item in assets
                    for a in ("x64", "arm64", "universal")
                    if a in item["name"].lower()
                )
            )
        guide = DOC + "publishing/runtime-targets/#" + name
        actions = ""
        for item in assets:
            filename = item["name"]
            cpu = next((a for a in ["x64", "arm64", "universal"] if a in filename.lower()), filename)
            actions += link(item["browser_download_url"], esc(cpu) + " ↓", "btn")
        if not actions:
            actions = button("#source", "Build from source")
        cards += f'''<section class="platform"><img src="/assets/{name}.webp" width="{w}" height="{h}" alt="">
        <h2>{os}</h2><p>{arch}</p>{actions}{link(guide, "Platform guide")}</section>'''
    tag = esc(latest["tag_name"]) if latest else "Source"
    status = (
        "Stable release<br>" + latest["published_at"][:10]
        if latest
        else "No stable SDK release on GitHub yet."
    )
    panel = f"""<aside class="paper"><h2>{tag}</h2><p>{status}</p>
    {link(url, icon("github") + " GitHub Releases ↗")}{link("/docs/#installation", icon("file-text") + " Installation")}
    {link("/changelog/", icon("folder") + " Version history")}</aside>"""
    notes = ""
    for r in items:
        name = esc(r["tag_name"])
        notes += f"""<section class="release ruled"><h2>{link(r["html_url"], name)} · {"Prerelease" if r["prerelease"] else "Stable"}</h2>
        <time>{r["published_at"][:10]}</time><pre>{esc(r["body"] or "")}</pre>"""
        ver = r["tag_name"].lstrip("v")
        if ver in VERSIONS:
            notes += link("/docs/" + ver + "/", "Documentation for " + name)
        for a in r["assets"]:
            notes += (
                "<p>"
                + link(a["browser_download_url"], esc(a["name"]))
                + f" · {a['size']:,} bytes<br><code>{esc(a['digest'] or '')}</code></p>"
            )
        notes += "</section>"
    build = """<section id="source" class="source ruled"><h2>Build from source</h2><div class="steps">"""
    for ic, t, d, u in [
        ("github", "Get the source", "Clone the Blit repository and open its root directory.", GIT),
        (
            "wrench",
            "Install dependencies",
            "Check the C17, CMake and library requirements.",
            "/docs/#installation",
        ),
        (
            "square-terminal",
            "Build the SDK",
            "Compile the tools and run the test suite.",
            DOC + "release/build-and-test/",
        ),
        (
            "gamepad-2",
            "Start a game",
            "Create a project and open your first window.",
            "/docs/#your-first-game",
        ),
    ]:
        build += link(u, f"<h3>{icon(ic)}{t}</h3>{d}")
    build += "</div></section>"
    page(
        "/downloads/",
        "Blit downloads",
        "Find Windows, Linux and macOS SDK releases, platform requirements and source installation instructions.",
        hero + '<div class="platforms">' + cards + panel + "</div>" + notes + build,
        picture="headland",
    )
    project_page(
        "/changelog/",
        "Changelog",
        "Release notes and migration instructions for Blit projects.",
        (notes or "<p>GitHub has no published releases yet.</p>")
        + "<nav>"
        + link(url, "All releases on GitHub")
        + link(DOC + "migration/", "Migrating from Blit 0.1.0")
        + "</nav>",
    )


def project_page(url, title, desc, body, pic="books"):
    page(
        url,
        title,
        desc,
        banner(title, desc, pic) + f'<article class="reading">{body}</article>',
        picture=pic,
    )


def project(items):
    downloads(items)
    project_page(
        "/community/",
        "Community",
        "Where to ask questions, report problems and follow development.",
        md(f"""## Follow the project

Read the [source and recent changes]({GIT}), follow [open issues]({GIT}/issues) or check [published releases]({GIT}/releases). To see how the project uses Blit, try one of the [example games](/showcase/).

## Share a question

Search the issue tracker for the same symptom first. Include a short program, the SDK revision, your operating system and the output you expected. Remove personal paths from logs. [Contribution guide](/contributing/)."""),
        "gamepad",
    )
    project_page(
        "/contributing/",
        "Contributing",
        "How to submit a bug report, feature proposal or patch.",
        md(f"""## Report a bug

[Open an issue]({GIT}/issues/new) with a minimal project, reproduction steps and the exact diagnostic. Include the operating system, CPU architecture and Blit revision. For rendering problems, include the GPU backend and a screenshot.

## Propose a feature

Describe a concrete game mechanic and the code it takes today. Explain the proposed behavior, ownership rules and compatibility impact.

## Submit a change

Build the [SDK and tests]({DOC}release/build-and-test/). Add a regression case for the changed behavior. Update the corresponding Markdown chapter under `reference/` or runnable file under `examples/`. Include the commands and results with your [pull request]({GIT}/pulls)."""),
    )
    partners = json.loads((DATA / "partners.json").read_text())
    body = "".join(
        "<h2>" + link(p["url"], esc(p["name"])) + "</h2><p>" + esc(p["role"]) + "</p>" for p in partners
    )
    project_page(
        "/partners/",
        "Partners",
        "Developers, studios and projects supporting Blit.",
        body
        or md(f"""## Working with Blit

There are no announced partnerships. If your team maintains a tool, port or integration and would like to collaborate, [contact the project]({GIT}/issues/new) with a public project link and the work you’d like to share.

To explore games built by the Blit project, visit the [showcase](/showcase/)."""),
        "ridge",
    )
    project_page(
        "/performance/",
        "Performance",
        "Frame timing, execution backends and asset loading.",
        md(
            f"""## What the tests measure

Three trials per workload on PikaOS x86-64, Ryzen 7 1700X and Radeon RX 6600. Release build with GCC, SDL offscreen Vulkan and RADV. Values are median thread CPU seconds for each workload, including a separate run mode that waits for GPU completion after submissions. Fencing changes the workload. CPU time does not measure GPU latency.

| Workload | Earlier build | Current build |
| --- | --- | --- |
| Simulation | 7.810 s | 7.422 s |
| Sprites | 4.875 s | 4.829 s |
| Particles | 1.640 s | 1.498 s |
| Sprites with fences | 4.810 s | 4.748 s |
| Particles with fences | 1.639 s | 1.450 s |

The simulation uses fixed virtual time with 100,000 movers, 5,000 changing entities, 385 bodies and 256 coroutines. With the same scene, warm-up and sample count, the 95th percentile frame time in throughput mode went from 71.67 to 68.28 ms for sprites and from 20.81 to 18.31 ms for particles. Fenced particle GPU p95 stayed close to 5 ms in both runs.

## Reproduce the comparison

- Earlier build [158ebf83de9073a81c7294146f2b64cf718dd5b4]({GIT}/commit/158ebf83de9073a81c7294146f2b64cf718dd5b4)
- Current build [06c061bfbc04ce9464c6a714428377fd37106818]({GIT}/commit/06c061bfbc04ce9464c6a714428377fd37106818)

Use the [benchmark procedure]({DOC}release/performance-workload/) and the same assets for both revisions. Keep separate profiles for VM, MIR and generated C. These scene results do not isolate individual execution backends.

"""
            + (DATA / "performance.md").read_text()
        ),
        "toolbox",
    )
    project_page(
        "/license/",
        "License",
        "Blit licensing and third-party acknowledgments.",
        "<pre>"
        + esc((ROOT / "LICENSE").read_text())
        + '</pre><h2 id="third-party">Third-party notices</h2><nav>'
        + link(GIT + "/blob/main/THIRD_PARTY.md", "Engine dependencies")
        + link("/assets/source-serif-license.txt", "Source Serif 4")
        + link("/assets/lucide-license.txt", "Lucide icons")
        + "</nav>",
    )
    project_page(
        "/search/",
        "Search",
        "Look up functions, language topics, examples and diagnostics.",
        '<a class="btn find" href="/docs/">Search Blit</a><nav>'
        + link(DOC, "Manual index")
        + link(LIB, "Library index")
        + link("/examples/", "Example programs")
        + "</nav>",
    )
    project_page(
        "/404.html",
        "Page not found",
        "The requested page could not be found.",
        button("/", "Back to Blit") + button("/docs/", "Read the Docs", True),
    )
