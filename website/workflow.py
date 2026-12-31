"""Development tool guides and built-in type reference pages."""

from ui import BASE, CATALOG, DOC, LIB, SDK_NAME, VERSION, banner, button, code, esc, link, md, page, slug, version_label


TOOLS = {
    "texture-font-editor": ("Texture Font Editor", "Map PNG glyphs, adjust spacing and export a reusable font."),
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
        "A single coordinate initializes both components. Vector rounding uses a whole-number precision from 0 through 15. "
        "`move_toward` stops at the target when the supplied step is large enough.",
        """position := vec2(2, 4)
target := vec2(10, 4)
assert(position.move_toward(target, 3) == vec2(5, 4))
assert(vec2.distance(position, target) == 8)
assert(vec2.UP.perpendicular() == vec2.RIGHT)
assert(vec2(12.345).round(2) == vec2(12.35))""",
    ),
    "rect": (
        "Axis-aligned areas for collision, drawing and layout.",
        "The constructor takes the left and top coordinates followed by the width and height. "
        "Dimensions are nonnegative. `position` and `size` are vector views. "
        "The read-only edges follow changes to the position and size. "
        "Containment includes the boundary, and a disjoint `intersection` returns `nil`.",
        """room := rect(16, 32, 80, 40)
assert(room.position == vec2(16, 32) and room.right == 96)
assert(rect.contains(room, vec2(24, 40)))
assert(room.intersection(rect(30, 40, 10, 10)) == rect(30, 40, 10, 10))""",
    ),
    "color": (
        "RGBA values for drawing, tinting and effects.",
        "RGB and alpha channels are whole numbers from 0 through 255. "
        "`color.from_hsv` takes hue in degrees and saturation and value from 0 through 1. "
        "An instance can convert back to HSV with `to_hsv`, which returns an owned dictionary. "
        "Pass one channel for grayscale, with an optional second channel for alpha. "
        "`lighten`, `darken` and `invert` preserve alpha. Use `with_alpha` to change alpha.",
        """assert(color(128, 200) == color.GRAY.with_alpha(200))
assert(color.RED.invert() == color.CYAN)
green := color.from_hsv(120, 1, 1, alpha = 200)
assert(green == #00ff00c8)
components := color.to_hsv(green)
assert(components.hue == 120 and components.alpha == 200)
free(components)""",
    ),
    "ninepatch": (
        "Keep the corners of a panel or button crisp while its center grows.",
        "The source rectangle and four border widths are given in whole pixels. "
        "A patch stores the geometry and fill rules. Draw it with the matching texture. "
        "Use the `patch` constants to select stretch or tile fills.",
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
         banner("Tools", "Build, inspect and publish a game.")
         + f"""<article class="reading tool-intro"><h2>From source to a standalone game</h2>
         <p>The compiler checks your script. The debugger and profiler help when a script runs
         but behaves differently than you expected. The publisher gathers the compiled program,
         a player and the assets it needs into a standalone build.</p></article>"""
         + f'<div class="samples tool-cards">{cards}</div>', "/tools/", "toolbox", "tools")

    title, summary = TOOLS["texture-font-editor"]
    url = "/tools/texture-font-editor/"
    guide = (BASE.parent / "reference/fontedit.md").read_text().split("\n", 1)[1]
    guide = guide.replace("(library.md#fonts-and-text)", f"({DOC}interfaces/fonts-and-text/)")
    picture = ('<figure><img src="/assets/texture-font-editor.webp" width="896" height="692" '
               'alt="Texture Font Editor displaying detected glyphs, their assignments and sample text."></figure>')
    body = (banner(title, summary) + '<article class="reading tool-guide">' + picture
            + md(guide) + button("/downloads/", "Download the SDK") + tool_links("texture-font-editor")
            + "</article>")
    page(url, title, summary, body, url, "toolbox", "tools")

    detail = {
        "debugger": ("Set a breakpoint in an update or signal handler. Inspect local bindings, stack frames and the current scene. "
                     "Launch from the editor or connect an adapter to the SDK tool.", "blitdbg --stdio",
                     DOC + "tools/debugger-and-ownership/"),
        "profiler": ("Profile a representative run. The report records function calls and the frame, allocation and GPU data "
                     "the selected platform can provide. Keep a copy before changing the game.",
                     "blitprof --output profile.json main.bl", DOC + "tools/profiling/"),
        "formatter": ("Run the formatter on changed scripts before review. The editor can apply the same formatting to an open document.",
                      "blitfmt --check main.bl\nblitfmt --write main.bl", DOC + "tools/formatting/"),
        "blitls": ("BlitLS reads open buffers and project files to understand how your code fits together. "
                   "With matching 0.4.0 tools, try named argument completion, active parameter highlighting "
                   "and Import Quick Fix while working on a call.",
                   "blitls --builtin vec2", DOC + "tools/language-server/"),
        "editors": ("Open your project folder in VS Code or VSCodium and pair the extension with its SDK. "
                    "The 0.4.0 integration includes snippets and folding for regions. "
                    "See the guide for Vim and Neovim setup as well.",
                    "blit --check main.bl", DOC + "editors/"),
        "publishing": ("Use blit.project to select the entry script, package identity and asset rules. Build the standalone game "
                       "and replay it from the resulting directory. The publisher uses the installed targets and game resources.",
                       "blit build", DOC + "publishing/build-a-game/"),
    }
    for key, (description, command, guide) in detail.items():
        title, summary = TOOLS[key]
        url = f"/tools/{key}/"
        body = (banner(title, summary) + '<article class="reading tool-guide"><h2>In a game project</h2>'
                + f"<p>{esc(description)}</p>" + code(command, "Terminal", "sh")
                + button(guide, f"Read the {title} guide") + tool_links(key) + "</article>")
        page(url, f"Blit {title}" if title != "BlitLS" else title, summary, body, url, "toolbox", "tools")


def type_signature(_, name, kind, result, *params):
    if kind == "field":
        return f"{name} : {result}"
    if kind == "constant":
        return f"{name} = {result}"
    arguments = ", ".join(param.removeprefix("?") + ("?" if param.startswith("?") else "") for param in params)
    return f"{name}({arguments}) -> {result}"


def types():
    extras = {"array": "Typed and resizable sequences", "dict": "Keyed collections and named records",
              "string": "Immutable Unicode text", "enum": "Named values and conversions", "date": "Calendar dates",
              "timer": "Scheduled timing", "signal": "Callbacks and event payloads", "random_generator": "Independent random streams",
              "checked_binary": "Typed binary reads and writes",
              "tile_room": "Streamed level instances"}
    introduction = (f'<p class="type-edition">{version_label(VERSION)} SDK reference.</p>'
                    '<p>Call constructors directly and instance methods on a value. A static function '
                    'such as <code>color.from_hsv</code> uses the type name. Follow the signature links '
                    'for defaults and parameter details. A trailing <code>?</code> marks an optional argument.</p>')
    cards = "".join(link(f"/docs/types/{kind}/", f"<h2>{kind}</h2><p>{summary}</p>")
                    for kind, (summary, _, _) in TYPE_GUIDES.items())
    other = "".join(f"<li>{link(LIB + kind + '/', kind)} · {description}</li>" for kind, description in extras.items())
    page("/docs/types/", "Built-in types", "Find constructors, properties and methods for Blit's built-in values.",
         banner("Built-in types", "Construct, inspect and use built-in values.")
         + f'<div class="type-intro">{introduction}</div><div class="samples type-cards">{cards}</div>'
         + f'<article class="reading tool-guide"><h2>Collections and other values</h2><ul>{other}</ul></article>',
         "/docs/types/", "books", "type-reference")
    for name, (summary, description, example) in TYPE_GUIDES.items():
        constructor = [row for row in CATALOG if row[0] == "core" and row[1] == name]
        module = [row for row in CATALOG if row[0] == name]
        constants = [row for row in module if row[2] == "constant"]
        static = [row for row in module if row[2] == "static"]
        props = [row for row in module if row[2] == "field"]
        methods = [row for row in module if row[2] == "method"]
        body = (banner(name, summary) + '<article class="reading tool-guide">'
                + f'<p class="type-edition">{version_label(VERSION)} SDK reference.</p>' + md(description))
        for heading, entries in (("Constructor", constructor), ("Constants", constants), ("Properties", props),
                                 ("Static functions", static), ("Instance methods", methods)):
            if not entries:
                continue
            body += f"<h2>{heading}</h2><ul>"
            for row in entries:
                href = LIB + row[0] + "/#" + slug(row[1])
                label = type_signature(*row)
                if row[2] in {"static", "constant"}:
                    label = name + "." + label
                body += "<li>" + link(href, f"<code>{esc(label)}</code>") + "</li>"
            body += "</ul>"
        body += '<h2>Try it</h2>' + code(example) + "<p>"
        body += link("/docs/types/", "All built-in types") + " · " + link(LIB + name + "/", "Standard library") + "</p></article>"
        page(f"/docs/types/{name}/", f"{name} type", summary, body, "/docs/types/", "books", "type-reference")
