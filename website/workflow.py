"""Development tool guides and built-in type reference pages."""

from ui import CATALOG, DOC, LIB, VERSION, banner, button, code, esc, link, md, page, slug, version_label


TOOLS = {
    "blitui": ("BlitUI", "Build the HUD and menus your game loads."),
    "debugger": ("Debugger", "Stop at a breakpoint and inspect game state, ownership and scene instances."),
    "profiler": ("Profiler", "Find expensive calls and measure CPU time, GPU work and allocations."),
    "formatter": ("Formatter", "Format Blit source with one command or your editor's formatting action."),
    "blitls": ("BlitLS", "Discover types, members and parameters while editing a game."),
    "editors": ("Editors", "Use the compiler, debugger and project schema from VS Code and VSCodium."),
    "publishing": ("Publishing", "Build a standalone game from its project manifest and assets."),
}


TYPE_GUIDES = {
    "vec2": (
        "Positions, directions and movement in two dimensions.",
        "Blit's drawing surface uses x to the right and y downward. "
        "A positive rotation turns clockwise in screen coordinates. Angles use degrees. "
        "Distances and movement deltas use the same units as the coordinates. "
        "`move_toward` stops at the target when the supplied step is large enough.",
        """position := vec2(2, 4)
target := vec2(10, 4)
assert(position.move_toward(target, 3) == vec2(5, 4))
assert(position.distance(target) == 8)""",
    ),
    "rect": (
        "Axis-aligned areas for collision, drawing and layout.",
        "The constructor takes the left and top coordinates followed by the width and height. "
        "Dimensions are nonnegative. `position` and `size` are vector views. "
        "Containment includes the boundary, and a disjoint `intersection` returns `nil`.",
        """room := rect(16, 32, 80, 40)
assert(room.position == vec2(16, 32))
assert(room.contains(vec2(24, 40)))
assert(room.intersection(rect(30, 40, 10, 10)) == rect(30, 40, 10, 10))""",
    ),
    "color": (
        "RGBA values for drawing, tinting and authored UI themes.",
        "RGB and alpha channels are whole numbers from 0 through 255. "
        "`color.from_hsv` takes hue in degrees and saturation and value from 0 through 1. "
        "An instance can convert back to HSV with `to_hsv`, which returns an owned dictionary. "
        "`lighten` and `darken` preserve alpha.",
        """green := color.from_hsv(120, 1, 1, alpha = 200)
assert(green == #00ff00c8)
components := green.to_hsv()
assert(components.hue == 120 and components.alpha == 200)
free(components)""",
    ),
    "ninepatch": (
        "Keep the corners of a panel or button crisp while its center grows.",
        "The source rectangle and four border widths are given in whole pixels. "
        "A patch stores the geometry and fill rules. Draw it with the matching texture, "
        "or attach it to a UI skin. Use the `patch` constants to select stretch or tile fills.",
        """import patch
frame := ninepatch(rect(0, 0, 12, 12), rect(3, 3, 3, 3), center = patch.fill.TILE)
assert(frame.source.width == 12 and frame.borders.x == 3)""",
    ),
}


def tool_links(current=None):
    return '<nav class="related-tools" aria-label="Related tools">' + "".join(
        link(f"/tools/{key}/", title) for key, (title, _) in TOOLS.items() if key != current
    ) + "</nav>"


def tools():
    cards = "".join(link(f"/tools/{key}/", f"<h2>{title}</h2><p>{description}</p>")
                    for key, (title, description) in TOOLS.items())
    page("/tools/", "Development tools", "Build, inspect and publish a game with the Blit SDK.",
         banner("Tools", "Build, inspect and publish a game.", "toolbox")
         + """<article class="reading tool-intro"><h2>From source to a standalone game</h2>
         <p>Write game logic in Blit, assemble retained interfaces in BlitUI and keep source,
         blueprints and publishing settings together in the project. The compiler and runtime share
         the same toolchain for local runs and standalone games.</p></article>"""
         + f'<div class="samples tool-cards">{cards}</div>', "/tools/", "toolbox", "tools")

    example = """import ui

fn open_settings() -> void
    print("Open settings")
end

hud := ui.load("assets/ui/hud.ui")
hud.nodes.settings.pressed.connect(open_settings)
ui.activate(hud.nodes.settings)
free(hud)"""
    pictures = '''<div class="designer-gallery">
      <figure><a href="/assets/blitui-hud.webp"><img src="/assets/blitui-hud.webp" width="1280" height="800"
        alt="BlitUI editing the Tidelight HUD with its hierarchy, design canvas and property inspector"></a>
        <figcaption>The Tidelight HUD in the design canvas.</figcaption></figure>
      <figure><a href="/assets/blitui-inventory.webp"><img src="/assets/blitui-inventory.webp" width="1280" height="800" loading="lazy"
        alt="BlitUI editing the Tidelight supply dialog and its retained controls"></a>
        <figcaption>The supply dialog uses a shared blueprint for its item rows.</figcaption></figure>
    </div>'''
    body = (banner("BlitUI", "Visual authoring for game interfaces.", "toolbox") + pictures
            + '''<article class="reading tool-guide"><h2>Design it. Name it. Access it.</h2>
            <p>Drag controls onto the hierarchy and arrange them with containers, anchors and layout guides.
            Name the settings button <code>settings</code>, then save the HUD as a blueprint.
            Use the same name in game code to connect the button's signal. Run this in a project containing
            that blueprint. The Development SDK provides named-node access.</p>'''
            + code(example, "Connect a named button")
            + '''<p>BlitLS completes the named controls and their signals when it can resolve the local blueprint.
            A linked component keeps its own scope, so two quest panels can each have a progress label.
            In Tidelight, <code>hud.nodes.samples.nodes.progress</code> reaches the label inside the
            samples panel. A node's signal connections end when the node is freed.</p>
            <h2>Build and maintain UI assets</h2><ul>
            <li>Drag a control to a new parent in the hierarchy. Use a container to lay out its children and the inspector to edit properties.</li>
            <li>Choose a texture region from a spritesheet and adjust ninepatch borders in the atlas editor.</li>
            <li>Apply themes to related controls and reuse authored blueprints for HUD panels, dialogs and collection rows.</li>
            <li>Open a project or blueprint directly. The project browser discovers related assets and helps repair missing resource links.</li>
            <li>Publish from the same project manifest. The builder includes the blueprint media used by the game.</li>
            </ul>'''
            + button(DOC + "interfaces/retained-ui/#navigate-named-nodes", "Read the UI guide")
            + tool_links("blitui") + "</article>")
    page("/tools/blitui/", "BlitUI visual interface designer", TOOLS["blitui"][1], body,
         "/tools/blitui/", "toolbox", "tools blitui")

    detail = {
        "debugger": ("Set a breakpoint in an update or signal handler. Inspect local bindings, stack frames and the current scene. "
                     "Launch from the editor or connect an adapter to the SDK tool.", "blitdbg --stdio",
                     DOC + "tools/debugger-and-ownership/"),
        "profiler": ("Profile a representative run. The report records function calls and the frame, allocation and GPU data "
                     "the selected platform can provide. Keep a copy before changing the game.",
                     "blitprof --output profile.json main.bl", DOC + "tools/profiling/"),
        "formatter": ("Run the formatter on changed scripts before review. The editor can apply the same formatting to an open document.",
                      "blitfmt --check main.bl\nblitfmt --write main.bl", DOC + "tools/formatting/"),
        "blitls": ("Follow a typed field into a built-in API or find a receiver method's declaration. Inspect a named UI control's "
                   "signals from the saved blueprint. The server reads open editor buffers as well as project files.",
                   "blitls --builtin vec2", DOC + "tools/language-server/"),
        "editors": ("Open the game folder in VS Code or VSCodium with the matching Blit extension. Start the debugger, use the SDK "
                    "formatter and get property and enum suggestions while editing blit.project.",
                    "blit --check main.bl", DOC + "editors/"),
        "publishing": ("Use blit.project to select the entry script, package identity and asset rules. Build the standalone game "
                       "and replay it from the resulting directory. The publisher uses the installed targets and game resources.",
                       "blit build", DOC + "publishing/build-a-game/"),
    }
    for key, (description, command, guide) in detail.items():
        title, summary = TOOLS[key]
        url = f"/tools/{key}/"
        body = (banner(title, summary, "toolbox") + '<article class="reading tool-guide"><h2>In a game project</h2>'
                + f"<p>{esc(description)}</p>" + code(command, "Terminal", "sh")
                + button(guide, f"Read the {title} guide") + tool_links(key) + "</article>")
        page(url, f"Blit {title}" if title != "BlitLS" else title, summary, body, url, "toolbox", "tools")


def type_signature(_, name, kind, result, *params):
    if kind == "field":
        return f"{name} : {result}"
    arguments = ", ".join(param.removeprefix("?") + ("?" if param.startswith("?") else "") for param in params)
    return f"{name}({arguments}) -> {result}"


def types():
    extras = {"array": "Typed and resizable sequences", "dict": "Keyed collections and named records",
              "string": "Immutable Unicode text", "enum": "Named values and conversions", "date": "Calendar dates",
              "timer": "Scheduled timing", "signal": "Callbacks and event payloads", "random_generator": "Independent random streams",
              "checked_binary": "Typed binary reads and writes", "ui_node": "Retained interface controls",
              "tile_room": "Streamed level instances"}
    introduction = (f'<p class="type-edition">{version_label(VERSION)} SDK reference.</p>'
                    '<p>Call constructors directly and instance methods on a value. A static function '
                    'such as <code>color.from_hsv</code> uses the type name. Follow the signature links '
                    'for defaults and parameter details. A trailing <code>?</code> marks an optional argument.</p>')
    cards = "".join(link(f"/docs/types/{kind}/", f"<h2>{kind}</h2><p>{summary}</p>")
                    for kind, (summary, _, _) in TYPE_GUIDES.items())
    other = "".join(f"<li>{link(LIB + kind + '/', kind)} · {description}</li>" for kind, description in extras.items())
    page("/docs/types/", "Built-in types", "Find constructors, properties and methods for Blit's built-in values.",
         banner("Built-in types", "Construct, inspect and use built-in values.", "books")
         + f'<div class="type-intro">{introduction}</div><div class="samples type-cards">{cards}</div>'
         + f'<article class="reading tool-guide"><h2>Collections and other values</h2><ul>{other}</ul></article>',
         "/docs/types/", "books", "type-reference")
    for name, (summary, description, example) in TYPE_GUIDES.items():
        constructor = [row for row in CATALOG if row[0] == "core" and row[1] == name]
        module = [row for row in CATALOG if row[0] == name]
        static = [row for row in module if name == "color" and row[1] == "from_hsv"]
        props = [row for row in module if row[2] == "field"]
        methods = [row for row in module if row[2] == "method" and row not in static]
        body = (banner(name, summary, "books") + '<article class="reading tool-guide">'
                + f'<p class="type-edition">{version_label(VERSION)} SDK reference.</p>' + md(description))
        for heading, entries in (("Constructor", constructor), ("Properties", props),
                                 ("Static functions", static), ("Instance methods", methods)):
            if not entries:
                continue
            body += f"<h2>{heading}</h2><ul>"
            for row in entries:
                href = LIB + row[0] + "/#" + slug(row[1])
                label = type_signature(*row)
                if row in static:
                    label = name + "." + label
                body += "<li>" + link(href, f"<code>{esc(label)}</code>") + "</li>"
            body += "</ul>"
        body += '<h2>Try it</h2>' + code(example) + "<p>"
        body += link("/docs/types/", "All built-in types") + " · " + link(LIB + name + "/", "Standard library") + "</p></article>"
        page(f"/docs/types/{name}/", f"{name} type", summary, body, "/docs/types/", "books", "type-reference")
