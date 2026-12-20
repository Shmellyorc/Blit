from ui import DATA, DOC, LIB, art, button, code, icon, link, md, page

FEATURES = [
    (
        "layers",
        "Advanced Blitting",
        "Mode 7, masks and canvases without writing shaders.",
        LIB + "blit/#mode7",
    ),
    (
        "grid-3x3",
        "Automatic Atlas Packing",
        "Rotate, pack and batch sprites.",
        DOC + "graphics/texture-mapping/",
    ),
    ("cpu", "VM, JIT & AOT", "Three execution paths. One language.", DOC + "tools/execution-backends/"),
    (
        "gamepad-2",
        "Built-in Game Systems",
        "Physics, audio, UI, networking, animation and tilemaps.",
        DOC + "worlds/rigid-body-physics/",
    ),
]
SYSTEMS = [
    ("panels-top-left", "Sprites & Animation", "Load sprites and play frame animations.", "animation"),
    ("grid-3x3", "Tilemaps", "Build worlds with LDtk and Tiled maps.", "tilemap"),
    ("video", "Camera & View", "Pixel snapping, zoom and screen transforms.", "camera"),
    ("layers", "Atlas Packer", "Reuse texture space across sprite draws.", "image"),
    ("audio-lines", "Audio", "Mix sounds with buses and spatial effects.", "audio"),
    ("gamepad-2", "Input", "Map actions to keys, mouse and gamepad.", "input"),
    ("braces", "Resources", "Preload assets and watch for changes.", "resource"),
    ("square-terminal", "Development Tools", "Design interfaces, debug scripts and profile a game.", "/tools/"),
    ("box", "Build & Deploy", "Publish for Windows, Linux and macOS.", None),
]


def feature(item, small=False):
    name, title, desc, target = item
    if small:
        if target is None:
            target = "/tools/publishing/"
        elif not target.startswith("/"):
            target = LIB + target + "/"
    heading = "h3" if small else "h2"
    return link(target, icon(name) + f"<div><{heading}>{title}</{heading}><p>{desc}</p></div>", "feature")


def home(download):
    hero = f"""<section class="hero">
    <picture><source media="(min-width:1200px)" srcset="/assets/coast.webp">{art("lighthouse")}</picture>
    <h1>Blit</h1><p class="slash">A complete 2D game engine<br>and toolkit.</p>
    <p class="intro">Write your game in Blit, draw sprites with built-in effects and publish a standalone game with the native toolchain.</p>
    <div class="actions">{download}{button("#features", "See the Features", True)}</div></section>"""
    strip = (
        '<section class="strip ruled" aria-label="Engine highlights">'
        + "".join(feature(f) for f in FEATURES)
        + "</section>"
    )
    demo = f"""<section class="demo ruled">
    <div class="paper"><h2 class="paint">See It in Action</h2><p>Load an illustration and draw it with Blit.</p>{button("/examples/first-blit/", "Try an Example")}</div>
    {code((DATA / "first-blit/main.bl").read_text())}
    <a class="frame" href="/examples/first-blit/"><img src="/assets/hilltop.webp" width="300" height="216" alt="Hilltop illustration displayed by the draw.blit example"></a></section>"""
    grid = "".join(feature(f, True) for f in SYSTEMS)
    features = f"""<section id="features" class="systems ruled"><div><h2>Built for<br>Real Games</h2>
    <p class="slash">From the first sprite to a standalone game, work in the same language.</p></div><div class="grid">{grid}</div></section>"""
    choices = [
        ("Shader-free 2D effects", LIB + "blit/"),
        ("Box2D physics", LIB + "physics/"),
        ("Fast iteration with hot reload", LIB + "resource/"),
        ("A language for games", DOC + "language/programs-and-bindings/"),
        ("Automatic backend selection", DOC + "tools/execution-backends/"),
        ("Standalone publishing", DOC + "publishing/build-a-game/"),
    ]
    end = f"""<section class="outro">{art("peaks")}<div><h2>Why Developers Choose Blit</h2>
    <div class="ticks">{"".join(link(u, t) for t, u in choices)}</div>
    {button("/docs/", "Start Building with Blit")}</div></section>"""
    details = [
        (
            "Drawing a world",
            f"""Rotate, tint or mirror a sprite with {link(LIB + "draw/#blit", "draw.blit")}. Draw to a canvas to reuse a layer, then clip or mask the result. Use Mode 7 for a repeating floor and a pixel-snapped camera with nearest filtering for crisp art. The runtime packs eligible regions into atlas pages, rotates placements to fit and batches compatible draws. Space becomes reusable after pending GPU work finishes.""",
        ),
        (
            "Building a level",
            f"""Register factories for imported map entities. Use {link(LIB + "physics/", "Box2D")} shapes for contacts, a spatial index for nearby objects and grid queries for pathfinding. Combine sprite animation, tweens and particles for motion. Retained UI supports themes, fonts and rich text. Route controls through actions, mix audio on buses and connect players with ENet and RPC. Steamworks needs an optional bridge.""",
        ),
        (
            "Writing the game",
            f"""Use inferred types for local values and annotations for function parameters. Store positions as vectors, states as enums and scores in packed arrays. Dictionaries and arrays can own their children. Closures share bindings, signals notify listeners and coroutines can wait for the next frame. Import native libraries and local modules in the same file.
        {code((DATA / "events.bl").read_text(), "events.bl")} {link("/examples/events/", "Run the scoreboard example")}""",
        ),
        (
            "Running and publishing",
            f"""The register VM runs the whole language. On supported Linux builds, MIR can compile suitable functions on first use. Publishing can compile them ahead of time through generated C. The VM handles the rest. Cache resources and preload large assets while the game runs. Use compact binary saves for player progress and XPacks for extra content. {link("/performance/", "See the measured workloads")}.""",
        ),
        (
            "Testing a build",
            f"""Use VS Code or VSCodium with the language server for completion and diagnostics. Format with blitfmt, step through callbacks with blitdbg and inspect performance with blitprof. Run headless tests and replay recorded input. Use publishing profiles and feature tags to select assets and behavior for each build. {link(DOC + "editors/", "Set up your editor")}.""",
        ),
    ]
    deep = '<section class="inside ruled"><h2>Inside Blit</h2>' + "".join(
        f"<details><summary>{t}</summary><div>{d}</div></details>" for t, d in details
    )
    deep += (
        "<nav>"
        + "".join(link(url, label) for url, label in [("/why-blit/", "Why Blit"), ("/docs/", "Docs"),
                                             ("/examples/", "Examples"), ("/tools/", "Tools"),
                                             ("/downloads/", "Downloads")])
        + "</nav></section>"
    )
    page(
        "/",
        "Blit — 2D game engine and programming language",
        "Explore sprite rendering, automatic atlas packing, native execution and the tools for building a standalone 2D game with Blit.",
        hero + strip + demo + features + end + deep,
        cls="home",
    )


def why():
    hero = f"""<section class="hero why">{art("ridge")}<h1>Why Blit</h1>
    <p class="slash">A focused 2D game framework<br>with a clear purpose.</p>
    <p class="intro">Blit puts drawing, simulation and publishing in one language. Write the game loop yourself or let the runtime drive it.</p>
    <div class="actions">{button("/docs/", "Get Started")}{button(DOC + "language/entry-lifecycle/", "Read the Docs", True)}</div></section>"""
    panels = [
        ("gamepad-2", "Direct control", "Draw in order and handle input on each frame."),
        ("layers", "Automatic packing", "Let the runtime place sprites and reclaim space."),
        ("code-xml", "Native execution", "Run a script, then build a standalone game."),
    ]
    strip = (
        '<section class="reasons ruled"><div class="paper"><h2 class="paint">Built for<br>2D games</h2></div>'
        + "".join(f"<div>{icon(i)}<h3>{t}</h3><p>{d}</p></div>" for i, t, d in panels)
        + "</section>"
    )
    body = md(f"""## A sprite’s path to the screen

A side-scroller needs predictable draw order, sharp pixels and an easy way to reuse a sheet of animation frames. Blit exposes those decisions in the drawing calls. You can use a canvas for a second view, a mask for a spotlight or [Mode 7]({LIB}blit/#mode7) for a road receding toward the horizon.

<div class="flow">Image or slice → Atlas or texture → Batched draws → Viewport</div>

The GPU still runs shaders. Blit supplies its own for Vulkan, Direct3D 12 and Metal. You control the operations and their parameters. If your game needs a custom fragment program, the built-in effects set a real limit. [Run the texture effects example](/examples/blit-showcase/).

## Why the atlas is automatic

Packing by hand ties art changes to export settings. Blit can rotate eligible regions on an atlas page, reuse a cached region for a smaller slice and grow the page set on demand. Compatible draws can share a batch. Frequently edited or large images use separate textures, as do mapping effects. Reclamation waits for queued draws to finish. [Read about sampling and placement]({DOC}graphics/texture-mapping/).

## Who owns a game object?

Consider a room with an array of enemies. Adopting a child makes its lifetime follow its owner. Borrowing it lets a callback read the object without deciding when it should die. You must keep the owner alive while the callback uses it. Releasing the room can invalidate outstanding borrows. The advantage is control over when large collections and resources are released. The cost is tracking ownership across callbacks. [Ownership and arrays]({DOC}language/types-and-numbers/#arrays-and-ownership).

## One loop, three execution paths

The register VM preserves debugging and runtime checks. MIR trades compilation time on the first call for native execution of eligible functions on supported Linux systems. Generated C moves that compilation to publish time when the toolchain and target allow it. Unsupported work stays in the VM. [Backend selection]({DOC}tools/execution-backends/).

## From the map to the player

[Signal Ridge](/examples/platformer/) loads an LDtk course, moves a character with physics and follows it with a camera. The same program draws the HUD and handles gamepad input. Native libraries exchange the language’s vectors, rectangles and handles directly.

Blit focuses on code-driven 2D games. Bring your own editor and art tools. Standalone packaging puts compiled scripts, a compatible player and selected assets together so players don’t have to install a development environment. [Build a game]({DOC}publishing/build-a-game/).""")
    page(
        "/why-blit/",
        "Why Blit",
        "How Blit handles 2D rendering, ownership, native execution and game distribution, with examples and trade-offs.",
        hero + strip + '<article class="reading">' + body + "</article>",
        picture="ridge",
    )
