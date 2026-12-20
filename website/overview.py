from ui import DATA, DOC, LIB, art, button, code, icon, link, md, page


def highlights(items):
    return '<div class="strip">' + "".join(
        link(target, icon(symbol) + f"<div><h2>{title}</h2><p>{description}</p></div>", "feature")
        for symbol, title, description, target in items
    ) + "</div>"


def home():
    hero = f"""<section class="hero">
    <img class="art beacon" src="/assets/beacon.webp" alt="" width="2041" height="770" fetchpriority="high">
    <h1>The 2D Game Engine<br>with Its Own Language</h1>
    <p class="intro">Make 2D games in Blit, a small language with built-in tools for drawing sprites, building worlds and playing sound. Ship your game on Windows, Linux and macOS.</p>
    <div class="actions">{link("/docs/", "Get Started" + icon("arrow-right"), "btn outline")}</div>
    <p class="facts">Open Source <b>·</b> Cross-Platform <b>·</b> No Shaders Required</p></section>"""
    top = highlights([
        ("gamepad-2", "Build Games", "Move a character, follow it with a camera and test collisions.", "/examples/platformer/"),
        ("layers", "Visual UI", "Design menus and HUDs in BlitUI with the Development SDK.", "/tools/blitui/"),
        ("package", "Pack & Publish", "Bundle a game with its assets. Ship extra levels as XPacks.", "/tools/publishing/"),
        ("code-xml", "Powerful Language", "Use signals for events and coroutines to wait for the next frame.", "#language"),
    ])
    effects = f"""<section id="features" class="effects">
    <div><h2>Advanced 2D Effects<br><span>Without Writing Shaders</span></h2>
    <p>Draw a road that stretches to the horizon. Blit projects a flat texture onto the ground with one Mode 7 call.</p>
    <ul class="ticks">
    <li>{link("/examples/road/", "Mode 7 projection")}</li>
    <li>{link(DOC + "graphics/clips-and-masks/", "Clipping and masks")}</li>
    <li>{link(DOC + "graphics/texture-mapping/", "Perspective and texture mapping")}</li>
    <li>{link(DOC + "graphics/palette-operations/", "Palette and color effects")}</li>
    <li>{link(DOC + "graphics/canvases/", "Offscreen canvases")}</li>
    </ul></div><a href="/examples/road/"><img alt="Open the source for the Mode 7 sunset road" width="320" height="144" src="/assets/road.webp"></a></section>"""
    cards = [
        ("/tools/blitui/", "BlitUI Designer", "Lay out controls, share themes and connect a button to your game code in the Development SDK.",
         "blitui-hud.webp", 670, 335, "Selecting a Play button in the BlitUI hierarchy"),
        ("/examples/grove/", "Maps & Worlds", "Load LDtk or Tiled maps. Use entity factories to spawn actors and stream rooms as the player moves.",
         "signal.webp", 256, 128, "A forest mill drawn from LDtk water and scenery layers"),
        (DOC + "graphics/texture-mapping/", "Automatic Atlas Packing", "Blit packs sprites together and batches compatible draws. The Development SDK also caches assets and evicts unused data.",
         "packing.svg", 300, 150, "A hero, tree, chest, crystal and sword packed together, with the sword rotated to fit"),
    ]
    features = '<section class="triptych">' + "".join(
        link(url, f'<img src="/assets/{image}" width="{w}" height="{h}" alt="{alt}"><h2>{title}</h2><p>{text}</p>')
        for url, title, text, image, w, h, alt in cards
    ) + "</section>"
    topics = [
        ("Variables and functions", "programs-and-bindings/"),
        ("Coroutines with await", "errors/#cooperative-execution"),
        ("Signals for game events", "errors/#signals"),
        ("Dictionaries and arrays", "types-and-numbers/"),
        ("Imports and modules", "imports-and-exports/"),
    ]
    language = f"""<section id="language"><div><h2>A Small, Clear Language</h2>
    <p>Start with a window and a draw function. Change the coordinates to move the square or try a different color.</p>
    <ul class="ticks">{"".join("<li>" + link(DOC + "language/" + path, title) + "</li>" for title, path in topics)}</ul></div>
    {code((DATA / "first-game.bl").read_text())}</section>"""
    bottom = highlights([
        ("bolt", "Three Execution Paths", "Run in the VM, use MIR JIT on Linux or build native AOT code.", DOC + "tools/execution-backends/"),
        ("monitor", "Publish Anywhere", "Desktop today. Development adds WASM32 and WASM64 with WebGPU and automatic WebGL 2 fallback.", DOC + "publishing/runtime-targets/"),
        ("layers", "Development Tools", "Use the debugger, profiler, formatter and language server.", "/tools/"),
        ("box", "XPacks", "Add maps, music and scripts to a game after launch.", DOC + "publishing/build-an-expansion/"),
    ])
    end = f"""<section class="outro"><img class="art" src="/assets/valley.webp" width="1997" height="788" alt="">
    {link("/downloads/", icon("download") + "Build Something with Blit", "btn")}
    <p class="facts">{link("/license/", "Open Source (MIT)")} <b>·</b> {link("/changelog/", "Active Development")} <b>·</b> {link("/showcase/", "Games, Tools, and More")}</p></section>"""
    page("/", "Blit · 2D game engine and programming language",
         "Build a 2D game in Blit. Try Mode 7, explore real projects and learn how to package a game for desktop or the web.",
         hero + top + effects + features + language + bottom + end, cls="home")


def why():
    hero = f"""<section class="hero why">{art("ridge")}<h1>Why Blit</h1>
    <p class="slash">Draw a scene in the order you want players to see it.</p>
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
