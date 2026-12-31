"""Build-time public release feed and project pages."""

import json
from html import escape as esc

from releases import platforms, release_notes
from ui import (
    DATA,
    DOC,
    GIT,
    LIB,
    PUBLISHED_VERSION,
    RELEASE_PENDING,
    ROOT,
    SDK_VERSION,
    VERSION,
    banner,
    button,
    icon,
    link,
    md,
    page,
)


def downloads(items):
    url = GIT + "/releases"
    summary = "Get Blit for your platform."
    if RELEASE_PENDING:
        summary = f"Blit {VERSION} downloads will be available after publication."
        if PUBLISHED_VERSION:
            summary += f" The published downloads below are for Blit {PUBLISHED_VERSION}."
    elif VERSION == "next" and PUBLISHED_VERSION:
        summary = f"Download the published Blit {PUBLISHED_VERSION} SDK for your platform."
    hero = banner("Downloads", summary)
    if VERSION == "next" and PUBLISHED_VERSION:
        hero += ('<p class="reading">Use the '
                 + link(f"/docs/{PUBLISHED_VERSION}/", f"Blit {PUBLISHED_VERSION} manual")
                 + ' with these downloads. The '
                 + link(DOC, f"Blit {SDK_VERSION} development manual")
                 + ' covers the upcoming SDK.</p>')
    notes = release_notes(items)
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
        hero + platforms(items) + notes + build,
        picture="headland",
    )
    project_page(
        "/changelog/",
        "Changelog",
        "Release notes and migration instructions for Blit projects.",
        (notes or "<p>GitHub has no published releases yet.</p>")
        + "<nav>"
        + link(url, "All releases on GitHub")
        + link(DOC + "migration/", f"Migrating to Blit {SDK_VERSION}")
        + "</nav>",
    )


def project_page(url, title, desc, body, pic="books"):
    page(
        url,
        title,
        desc,
        banner(title, desc) + f'<article class="reading">{body}</article>',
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

| Workload | Earlier build | Comparison build |
| --- | --- | --- |
| Simulation | 7.810 s | 7.422 s |
| Sprites | 4.875 s | 4.829 s |
| Particles | 1.640 s | 1.498 s |
| Sprites with fences | 4.810 s | 4.748 s |
| Particles with fences | 1.639 s | 1.450 s |

The simulation uses fixed virtual time with 100,000 movers, 5,000 changing entities, 385 bodies and 256 coroutines. With the same scene, warm-up and sample count, the 95th percentile frame time in throughput mode went from 71.67 to 68.28 ms for sprites and from 20.81 to 18.31 ms for particles. Fenced particle GPU p95 stayed close to 5 ms in both runs.

## Reproduce the comparison

- Earlier build [158ebf83de9073a81c7294146f2b64cf718dd5b4]({GIT}/commit/158ebf83de9073a81c7294146f2b64cf718dd5b4)
- Comparison build [06c061bfbc04ce9464c6a714428377fd37106818]({GIT}/commit/06c061bfbc04ce9464c6a714428377fd37106818)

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
