from ui import DATA, DOC, LIB, SITE_VERSION, button, coastal_hero, code, icon, link, md, page


def highlights(items):
    return '<div class="feature-spacing"><div class="strip">' + "".join(
        link(target, icon(symbol) + f"<div><h2>{title}</h2><p>{description}</p></div>", "feature")
        for symbol, title, description, target in items
    ) + "</div></div>"


def home():
    version = f"Blit {SITE_VERSION}" if SITE_VERSION else "MIT licensed"
    hero = coastal_hero(
        "A Code-First 2D Framework<br>with Its Own Language",
        "Write your game rules, draw a 2D world and handle input in Blit. The language and runtime share one SDK, from the first script to a desktop or web build.",
        f"""<div class="actions">{link("/docs/", "Get Started" + icon("arrow-right"), "btn outline")}</div>
    <p class="facts">Open Source <b>·</b> Cross-Platform <b>·</b> {version}</p>""",
    )
    top = highlights([
        ("gamepad-2", "A Platformer in Blit", "See how input, physics and a following camera work together in a playable course.", "/examples/platformer/"),
        ("layers", "Scenes & Transitions", "Let the world, HUD and menus keep their own state in separate layers.", DOC + "interfaces/layered-scenes/"),
        ("package", "Expansion Packs", "Mount extra maps, music and scenes in an installed game.", DOC + "publishing/build-an-expansion/"),
        ("code-xml", "The Blit Language", "Connect game events to signals and let a coroutine wait while frames keep running.", "#language"),
    ])
    effects = f"""<section id="features" class="effects">
    <div><h2>2D Effects<br><span>Without Writing Shaders</span></h2>
    <p>This road starts with a flat texture. Mode 7 changes how the texture is sampled across the screen, so the ground appears to recede toward the horizon. Masks and offscreen canvases give you other ways to compose a frame.</p>
    <ul class="ticks">
    <li>{link("/examples/road/", "Mode 7 projection")}</li>
    <li>{link(DOC + "graphics/clips-and-masks/", "Clipping and masks")}</li>
    <li>{link(DOC + "graphics/texture-mapping/", "Perspective and texture mapping")}</li>
    <li>{link(DOC + "graphics/palette-operations/", "Palette and color effects")}</li>
    <li>{link(DOC + "graphics/canvases/", "Offscreen canvases")}</li>
    </ul></div><a href="/examples/road/"><img alt="Open the source for the Mode 7 sunset road" width="320" height="144" src="/assets/road.webp"></a></section>"""
    cards = [
        ("/tools/texture-font-editor/", "Texture Font Editor", "Map characters to the glyphs in a PNG sheet. Preview labels and adjust spacing before using the font in the game.",
         "texture-font-editor.webp", 896, 692, "Texture Font Editor mapping the glyphs of a pixel-art alphabet"),
        ("/examples/grove/", "Maps & Worlds", "Keep terrain and entity placement in LDtk or Tiled. Read those layers when drawing a level or creating the actors that play in it.",
         "signal.webp", 256, 128, "A forest mill drawn from LDtk water and scenery layers"),
        (DOC + "graphics/texture-mapping/", "Automatic Atlas Packing", "Eligible sprites share texture space automatically. Slices can reuse that space, and compatible draws can be issued together.",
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
    language = f"""<section id="language"><div><h2>How a Blit Script Draws</h2>
    <p>The top-level code opens the window once. Blit then calls <code>draw()</code> for each frame and presents the result. Add an update function when the picture needs to react to time or input.</p>
    <ul class="ticks">{"".join("<li>" + link(DOC + "language/" + path, title) + "</li>" for title, path in topics)}</ul></div>
    {code((DATA / "first-game.bl").read_text())}</section>"""
    bottom = highlights([
        ("bolt", "Three Execution Paths", "Run in the VM, use MIR JIT on Linux or build native AOT code.", DOC + "tools/execution-backends/"),
        ("monitor", "Desktop & Web Builds", "Package your scripts and assets with a player for the platform you choose.", DOC + "publishing/runtime-targets/"),
        ("layers", "Development Tools", "Follow a value in the debugger, measure a frame or look up a call from your editor.", "/tools/"),
        ("box", "Asset Loading", "Prepare images and sound before revealing the scene that needs them.", DOC + "data/resource-inspection/#asset-preloading"),
    ])
    end = f"""<section class="outro"><img class="art" src="/assets/valley.webp" width="1997" height="788" alt="">
    {link("/downloads/", icon("download") + "Download Blit", "btn")}
    <p class="facts">{link("/license/", "Open Source (MIT)")} <b>·</b> {link("/changelog/", "Version history")} <b>·</b> {link("/showcase/", "Showcase")}</p></section>"""
    page("/", "Blit · Code-first 2D game framework and programming language",
         "Build a 2D game in Blit. Try Mode 7, explore real projects and learn how to package a game for desktop or the web.",
         hero + top + effects + features + language + bottom + end, cls="home")


def why():
    hero = f"""<section class="hero why"><h1>Why Blit</h1>
    <p class="slash">Draw a scene in the order you want players to see it.</p>
    <p class="intro">Blit exposes how a 2D frame is put together. Gameplay uses world coordinates, a camera maps them into the view, and drawing commands paint the selected surface in order.</p>
    <div class="actions">{button("/docs/", "Get Started")}{button(DOC + "language/entry-lifecycle/", "Read the Docs", True)}</div></section>"""
    panels = [
        ("gamepad-2", "Direct control", "Choose how drawing, input and simulation fit into the frame."),
        ("layers", "Automatic packing", "Keep one set of artwork while Blit manages texture placement."),
        ("code-xml", "Native execution", "Use the same source for a development run and a standalone package."),
    ]
    strip = (
        '<section class="reasons ruled"><h2 class="paint">Built for 2D games</h2>'
        + "".join(f"<div><h3>{icon(i)}{t}</h3><p>{d}</p></div>" for i, t, d in panels)
        + "</section>"
    )
    body = md(f"""## A sprite’s path to the screen

A side-scroller needs predictable draw order, sharp pixels and an easy way to reuse a sheet of animation frames. Blit exposes those decisions in the drawing calls. You can use a canvas for a second view, a mask for a spotlight or [Mode 7]({LIB}blit/#mode7) for a road receding toward the horizon.

<div class="flow">Image or slice -&gt; Atlas or texture -&gt; Batched draws -&gt; Viewport</div>

Blit supplies shaders for its drawing operations on Vulkan, Direct3D 12 and Metal. You choose the operations, their parameters and their order. If an effect needs a custom fragment program, the supplied operations define what you can build. [Run the texture effects example](/examples/blit-showcase/).

## Why the atlas is automatic

Replace a sprite in your art folder and run the game again. Blit finds space for it in the atlas and can turn it sideways to fit. It still appears the right way up in your game. A slice can reuse the same space, and Blit can draw compatible sprites together.

Large images and images you edit often can use separate textures. Repeated regions can reuse atlas space when the mapping supports their placement. Blit waits for pending draws to finish before it reuses the space. [Read about sampling and placement]({DOC}graphics/texture-mapping/).

## Who owns a game object?

A room can own its enemies while the HUD borrows one to display its health. The two refer to the same enemy. Removing the room releases the enemies it owns, so the HUD must stop using its borrow before cleanup. A module-owned sprite sheet can stay live across several rooms. [Learn how to share game objects safely]({DOC}language/types-and-numbers/#arrays-and-ownership).

<h2 id="one-loop-three-execution-paths">From script to package</h2>

Run a script with the VM while editing, then publish a package that players can open without the SDK. Eligible functions can run through MIR on supported Linux systems or compile as generated C at publish time. Other work can still run in the VM. [Backend selection]({DOC}tools/execution-backends/).

## From the map to the player

[Signal Ridge](/examples/platformer/) loads an LDtk course, moves a character with physics and follows it with a camera. The same program draws the HUD and handles gamepad input. For a smaller example, [open the forest mill](/examples/grove/). Its LDtk file describes the stream and tells Blit where to place each tree, fence and building.

Write gameplay, input and drawing in Blit. Use your preferred art and code editors. Standalone packaging puts compiled scripts, a compatible player and selected assets together so players don’t have to install a development environment. [Build a game]({DOC}publishing/build-a-game/).""")
    page(
        "/why-blit/",
        "Why Blit",
        "How Blit handles 2D rendering, ownership, native execution and game distribution, with examples and trade-offs.",
        hero + strip + '<article class="reading">' + body + "</article>",
        picture="ridge",
    )
