"""Turn public SDK chapters and the native catalog into versioned manuals."""

import json
import re
from collections import defaultdict
from html import escape as esc

from lxml import html

from examples import EXAMPLES, USES
from library_help import parameters, quick_examples, result_help
from guide_examples import illustrate, load_examples
from ui import (
    BUILTIN_GUIDES,
    CATALOG,
    DATA,
    DOC,
    GIT,
    LIB,
    SECTION_TITLES,
    ROOT,
    SDK_NAME,
    SDK_VERSION,
    PUBLISHED_VERSION,
    RELEASE_PENDING,
    SYMBOLS,
    VERSION,
    banner,
    edition_links,
    button,
    code,
    icon,
    link,
    md,
    modules,
    page,
    slug,
    sym,
    turn_link,
    version_label,
)

GROUPS = {
    "language": ("Language", "code-xml"),
    "tools": ("Runtime & tools", "layers"),
    "graphics": ("Graphics", "image"),
    "audio": ("Audio", "volume-2"),
    "input": ("Input", "gamepad-2"),
    "worlds": ("Physics & maps", "box"),
    "interfaces": ("Scenes & text", "app-window-mac"),
    "networking": ("Networking", "network"),
    "data": ("Assets & data", "folder"),
    "libraries": ("Core libraries", "braces"),
    "publishing": ("Build & publish", "package"),
    "migration": ("Migration", "git-branch"),
    "release": ("Qualification", "monitor"),
}
LIB_GROUPS = {
    "Core": ("box", "core array dict string signal enum timer"),
    "Math": ("sigma", "math random random_generator noise easing"),
    "Game values": ("crosshair", "vec2 rect color geometry"),
    "Graphics": (
        "image",
        "window monitor draw image blit canvas camera font animation tween particles patch ninepatch",
    ),
    "Audio": ("volume-2", "audio"),
    "Input": ("gamepad-2", "input"),
    "Worlds & physics": ("grid-3x3", "tilemap tile_room grid spatial pathfinding physics"),
    "Scenes & text": ("app-window-mac", "scene locale text"),
    "Networking": ("network", "net tcp udp socket rpc http ws steam"),
    "Files & assets": ("folder", "path fs resource archive xpack"),
    "Data formats": ("braces", "binary checked_binary json compress"),
    "System & tools": ("wrench", "date time system test runtime debug"),
}
CHAPTERS = {}
LOOKUP = {}
RELATED = defaultdict(list)
NAV_DOC = {t: (i, []) for t, i in GROUPS.values()}
NAV_LIB = {}
PRACTICAL_GUIDES = {}
PRACTICAL_INDEX = DOC + "#practical-guides-by-module"
ROWS = defaultdict(list)
for row in CATALOG:
    ROWS[row[0]].append(row)
for title, (ic, names) in LIB_GROUPS.items():
    NAV_LIB[title] = (ic, [(LIB + n + "/", n) for n in names.split()])
assert {n for _, names in LIB_GROUPS.values() for n in names.split()} == modules
module_tip_rows = [line.split(" ", 1) for line in (DATA / "module-tips.txt").read_text().splitlines()]
MODULE_TIPS = dict(module_tip_rows)
if len(MODULE_TIPS) != len(module_tip_rows) or set(MODULE_TIPS) != modules or not all(MODULE_TIPS.values()):
    raise ValueError("Every public module and built-in type needs one practical tip")
NOTES = {}
CALL_FORMS = defaultdict(list)
DIAGS = {
    "BL0001": (
        "A request exceeds the available memory.",
        "Requesting an unbounded buffer",
        "Limit the input size and release unused assets before retrying.",
    ),
    "BL1001": (
        "Source files must contain valid UTF-8 text.",
        "A .bl file saved as UTF-16",
        "Resave the file as UTF-8 without embedded NUL bytes.",
    ),
    "BL1002": ("A string or number has an incomplete token.", "x := 1e", "x := 1e2"),
    "BL1003": (
        "A statement has missing punctuation or keywords.",
        "if true print(1) end",
        "if true then print(1) end",
    ),
    "BL2001": (
        "An assignment conflicts with its declared type.",
        'x : int = "5"',
        "x : int = 5",
    ),
    "BL2002": (
        "A call references an unbound name.",
        "print(missing)",
        "missing := 0\nprint(missing)",
    ),
    "BL2003": (
        "A returned collection has no owner.",
        "copy([1])",
        "a := [1]\nb := copy(a)\nfree(b)\nfree(a)",
    ),
    "BL2004": (
        "The call runs and Blit releases the unused bytes, HSV dictionary or enum array. Store the result to keep it.",
        "import binary\nbinary.encode(17)",
        "import binary\npacket := binary.encode(17)\nassert(binary.decode(packet) == 17)\nfree(packet)",
    ),
    "BL3001": (
        "The requested module cannot be resolved.",
        "import missing_module",
        "import math\nprint(math.PI)",
    ),
    "BL3101": (
        "A literal path supplied to a local-only API does not exist.",
        'import system\nsystem.open_folder("assets/missing")',
        "Select an existing folder from the editor's path suggestions.",
    ),
    "BL4001": (
        "The compiler produced an invalid instruction or register reference.",
        "Continuing after a bytecode validation failure",
        "Keep the source and SDK version. Rebuild with a clean SDK and report a reproducible compiler failure.",
    ),
    "BL4002": (
        "The image format or player version is incompatible.",
        "Opening a v4 image with a v3-only player",
        "Rebuild and distribute the matching player with the image.",
    ),
    "BL4101": (
        "A publishing input or selected target is unavailable.",
        "blit build --target linux-missing",
        "blit build --target linux-x64   (with the matching bundle)",
    ),
    "BL5001": (
        "A runtime operation, such as a bounds check, borrowed release, repeated release or stale access, failed.",
        "a := [7]\nprint(a[1])",
        "a := [7]\nprint(a[0])\nfree(a)",
    ),
    "BL5002": (
        "An owning allocation survived normal shutdown. Keep the owning reference accessible when passing a fresh allocation to a borrowed parameter.",
        "a := [1]",
        "a := [1]\nfree(a)",
    ),
    "BL5004": (
        "Allocation tracking ran out of history storage.",
        "Relying on an incomplete list of release sites",
        "Reduce the reproduction and rerun with --debug-memory. Check the first warning.",
    ),
    "BL5201": (
        "No enabled catalog contains the requested key.",
        "Requesting menu.play with no matching translation",
        "Add menu.play to the active or fallback catalog and reload it.",
    ),
    "BL6001": (
        "A file needs formatting or the formatter cannot write it.",
        "blitfmt --check main.bl on an unformatted file",
        "Run blitfmt --write main.bl in a writable directory and repeat the check.",
    ),
    "BL6003": (
        "The crash report destination is unavailable.",
        "--crash-report missing/failure.json with no parent folder",
        "Choose a new filename inside an existing writable folder.",
    ),
}


def group_for(title):
    if title in ("Audio playback", "Input"):
        return title.split()[0].lower()
    for group, names in {
        "worlds": "Grid|Spatial indexing|Rigid-body physics|Tilemaps|Pathfinding|Geometry",
        "interfaces": "Fonts and text|Localization|Text|Layered scenes",
        "networking": "ENet multiplayer|Remote procedure calls|TCP and UDP|HTTP and WebSockets|Steamworks",
        "data": "Paths|Files and streams|Binary primitives|JSON|Compression|Asset archives|Expansion packs|Resource conventions|Resource inspection",
        "libraries": "Core|Math|Random|Noise|Easing|System|Dates|Time",
        "tools": "Tests|Runtime statistics",
    }.items():
        if title in names.split("|"):
            return group
    return "graphics"


def chapters():
    for file in [
        "language",
        "compiler",
        "editors",
        "library",
        "project",
        "publishing",
        "migration",
        "release",
    ]:
        raw = (ROOT / "reference" / f"{file}.md").read_text()
        parts = re.split(r"^## (.+)$", raw, flags=re.M)
        if file in ["editors", "migration", "project"]:
            parts = ["", raw.splitlines()[0][2:], raw.split("\n", 1)[1]]
        intro = parts[0].split("\n", 1)[1].strip() if parts[0] else ""
        current = []
        for i in range(1, len(parts), 2):
            title = parts[i]
            source = (intro + "\n\n" if i == 1 else "") + parts[i + 1].strip()
            group = (
                group_for(title)
                if file == "library"
                else "tools"
                if file in ["compiler", "editors"]
                else "publishing"
                if file == "project"
                else file
            )
            url = DOC + (file if file in ["editors", "migration", "project"] else group + "/" + slug(title)) + "/"
            if i == 1:
                LOOKUP[file + ".md"] = url
            LOOKUP[file + ".md#" + slug(title)] = url
            for sub in re.findall("^#{2,4} (.+)$", source, re.M):
                LOOKUP[file + ".md#" + slug(sub)] = url + "#" + slug(sub)
            NAV_DOC[GROUPS[group][0]][1].append((url, title))
            if file == "library":
                current = re.findall(r"`import (\w+)`", source) or (
                    ["core"] if title == "Core" else current
                )
                for module in current:
                    RELATED[module].append((url, title))
                collect_notes(source, current)
            CHAPTERS[url] = (file, title, source)
    for child, parent in {
        "random_generator": "random",
        "checked_binary": "binary",
        "timer": "time",
        "tile_room": "tilemap",
    }.items():
        RELATED[child] = RELATED[parent]
    for module in [
        "vec2",
        "color",
        "rect",
        "array",
        "dict",
        "enum",
        "string",
        "signal",
        "core",
    ]:
        key = {
            "vec2": "game-values",
            "rect": "game-values",
            "color": "game-values",
            "array": "arrays-and-ownership",
            "dict": "dictionaries",
            "enum": "enums",
            "signal": "signals",
            "string": "strings",
        }.get(module, "types-and-numbers")
        RELATED[module].append((LOOKUP["language.md#" + key], key.replace("-", " ").title()))


def documented_form(arguments):
    # A signature names its parameters. Exclude inline example calls with
    # literal or computed positional expressions from the default inventory.
    parts = []
    depth = start = 0
    for token in re.finditer(r'"(?:\\.|[^"\\])*"|[()[\]{},]', arguments):
        char = token.group()
        if char in ("(", "[", "{"):
            depth += 1
        elif char in (")", "]", "}"):
            depth -= 1
        elif char == "," and depth == 0:
            parts.append(arguments[start:token.start()].strip())
            start = token.end()
    parts.append(arguments[start:].strip())
    return all(
        not part or part in ("…", "...") or
        re.fullmatch(r"[a-zA-Z_]\w*(?:\s*:\s*[^=]+)?(?:\s*=\s*.+)?", part)
        for part in parts
    )


def collect_notes(source, current):
    # Keep the documented call forms alongside the compiler type table.
    # Include named arguments, default values and collection overloads.
    default_module = next(iter(current), None)
    prose = re.sub(r"```.*?```", "", source, flags=re.S)
    for raw in re.findall(r"`([^`]+)`", prose):
        call = " ".join(raw.split()).split(" -> ")[0]
        awaited = call.startswith("await ")
        call = call.removeprefix("await ")
        match = re.fullmatch(r"(?:(\w+)\.)?(\w+)\((.*)\)", call)
        if not match or not documented_form(match[3]):
            continue
        module = match[1] or default_module
        if module is None:
            continue
        if module == "buffer":
            module = "checked_binary"
        key = (module, match[2])
        if not any(r[1] == key[1] for r in ROWS.get(module, ())):
            continue
        if " = " not in call and key not in [
            ("core", "add"),
            ("core", "convert"),
            ("core", "find"),
            ("core", "remove"),
        ]:
            continue
        if not match[1] and module != "core":
            call = module + "." + call
        form = "await " + call if awaited else call
        if form not in CALL_FORMS[key]:
            CALL_FORMS[key].append(form)
    for line in source.splitlines():
        if not line.startswith("| `"):
            continue
        cols = line.strip("|").split("|")
        if len(cols) != 2:
            continue
        for mod, fn in re.findall(r"(?:(\w+)\.)?(\w+)\(", cols[0]):
            mod = "checked_binary" if mod == "buffer" else mod or default_module
            if mod and sym(mod, fn) in SYMBOLS:
                if mod == "core" and (mod, fn) in NOTES:
                    NOTES[mod, fn] += " " + cols[1].strip()
                else:
                    NOTES.setdefault((mod, fn), cols[1].strip())


def rewrite(source, file):
    def fix(m):
        href = m[1]
        if href.startswith("http"):
            return m[0]
        if href.startswith("#"):
            href = file + ".md" + href
        if href.startswith("../examples/"):
            href = EXAMPLES[href[12:-3]]
        elif href == "../THIRD_PARTY.md":
            href = "/license/#third-party"
        elif href == "../schemas/blit.project.schema.json":
            href = "/blit.project.schema.json"
        elif href == "fontedit.md":
            href = "/tools/texture-font-editor/"
        else:
            href = LOOKUP[href]
        return "](" + href + ")"

    return re.sub(r"(?<!\barray\[byte)\]\(((?:\.\./|#|[a-z-]+\.md)[^)]*)\)", fix, source)


def search_field(lib):
    label = "Search the standard library" if lib else "Search docs"
    return link("/search/", icon("search") + label + "…<kbd>Ctrl + K</kbd>", "find")


def side(url, lib):
    root = "/stdlib/" if lib else "/docs/"
    nav = NAV_LIB if lib else NAV_DOC
    if lib:
        links = link(root, "Overview", "selected" if url == root else "")
        links += link(PRACTICAL_INDEX, "Practical guides by module")
        links += f'<strong class="module-nav-title">Modules &amp; types ({len(modules)})</strong>'
    else:
        start = [("", "Overview"), ("installation", "Installation"), ("your-first-game", "Your First Game"),
                 ("project-structure", "Project Structure"), ("next-steps", "Next Steps")]
        links = search_field(False)
        links += link(PRACTICAL_INDEX, "Practical guides by module")
        links += f'<details {"open" if url == root else ""}><summary>{icon("book-open")}Get Started</summary>'
        links += "".join(link(root + ("#" + key if key else ""), title,
                              "selected" if url == root and key == "your-first-game" else "") for key, title in start)
        links += "</details>"
        links += edition_links(root, url)
    for group, (ic, items) in nav.items():
        current = any(u == url for u, _ in items)
        children = "".join(link(u, esc(t), "selected" if u == url else "") for u, t in items)
        count = f' <span class="module-count">({len(items)})</span>' if lib else ""
        links += (f'<details data-group="{root + slug(group)}" {"open" if current else ""}>'
                  f'<summary>{icon(ic)}{esc(group)}{count}</summary>{children}</details>')
    if lib:
        links += edition_links(root, url)
    links += link(LIB if lib else DOC, "Full index", "selected" if url == (LIB if lib else DOC) else "")
    return f"""<details class="contents"><summary>Browse {SECTION_TITLES[root]}</summary>
    <nav aria-label="Chapters">{links}</nav></details>"""


POPULAR = dict(draw="palette", window="monitor", input="gamepad-2", time="clock", random="box",
               math="sigma", image="image", audio="volume-2", tilemap="grid-3x3", physics="layers",
               net="network", fs="folder", json="braces")


def manual(url, title, body, description, lib=False, landing=False, related="", tip="", introduction=""):
    root = "/stdlib/" if lib else "/docs/"
    picture = "toolbox" if lib else "books"
    hero = ""
    if lib:
        hero = banner("Standard Library", "The built-in libraries for games, graphics, audio, input, maps and more.")
        hero += search_field(True)
    tree = html.fragment_fromstring(body, create_parent="article")
    jumps = []
    if landing and not lib:
        jumps.append(link("#your-first-game", "Your First Game"))
    for el in tree.xpath(".//h2|.//h3|.//h4"):
        name = el.text_content().strip()
        if not el.get("id"):
            el.set("id", slug(name))
        if lib and landing and "(" in name:
            name = name.split(".")[-1].split("(")[0] + "()"
        if lib and title in ROWS and not landing and el.get("class") == "paint":
            continue
        if el.tag != "h4" or lib:
            jumps.append(link("#" + el.get("id"), esc(name)))
    for table in tree.findall(".//table"):
        box = html.Element(
            "div",
            {
                "class": "scroll",
                "tabindex": "0",
                "role": "region",
                "aria-label": "Reference table",
            },
        )
        table.addnext(box)
        box.append(table)
    body = html.tostring(tree, encoding="unicode")
    if not lib:
        if not related:
            related = "".join(html.tostring(a, encoding="unicode") for a in tree.xpath(".//nav/a")[:4])
        related = related or link("/docs/", "Your First Game") + link("/examples/", "Examples")
        if not landing:
            body = (md(introduction) if introduction else f'<p class="lead">{esc(description)}</p>') + body
    else:
        tip, related = module_panel(title, related)
    if tip:
        tip = f'<aside class="tip"><strong>{icon("tip")} Tip</strong>{md(tip)}</aside>'
    extra = f'<aside class="related"><strong>Related</strong>{related}</aside>' if related else ""
    label = "On This Page"
    toc = (f'<details class="onpage"><summary>{icon("list")} {label}</summary>'
           + f'<nav aria-label="On this page" data-title="{label}">' + "".join(jumps) + "</nav>"
           + tip + extra + "</details>")
    ordered = [(root, "Overview" if lib else "Getting Started")] + [
        it for _, items in (NAV_LIB if lib else NAV_DOC).values() for it in items
    ]
    idx = next((i for i, (u, t) in enumerate(ordered) if u == url), 0)
    around = (turn_link(*ordered[idx - 1], previous=True) if idx else "") + (
        turn_link(*ordered[idx + 1]) if idx + 1 < len(ordered) else ""
    )
    group = next((group for group, (_, items) in NAV_DOC.items() if any(u == url for u, _ in items)), "Get Started")
    bread = link("/", "Home") + " › " + link(root, "Docs") + f" › {esc(group)} › {esc(title)}"
    heading = "h2" if lib else "h1"
    if not lib and not tree.xpath(".//h2"):
        body = re.sub(r"(<[\/]?h)([34])\b", lambda m: m[1] + str(int(m[2]) - 1), body)
    marker = icon(POPULAR.get(title, "box")) if lib and title in ROWS else ""
    title_id = ' id="your-first-game"' if landing and not lib else ""
    title_class = "chapter-title full-index-title" if lib and url == LIB else "chapter-title"
    heading_html = f'<{heading}{title_id} class="{title_class}">{marker}{esc(title)}</{heading}>'
    if lib and marker:
        heading_html += '<span class="module-kind">' + ('Module' if imported(title) else 'Built in') + '</span>'
    if VERSION == "next":
        body += (f'<p class="hint">Development documentation for the unreleased SDK. '
                 f'This edition covers the {SDK_NAME}.')
        if PUBLISHED_VERSION:
            published = link(root + PUBLISHED_VERSION + "/", f"Blit {PUBLISHED_VERSION}")
            body += f' Read the manual for {published} if you installed the published version.'
        body += '</p>'
    manual_class = "manual" if lib else "manual guide-manual"
    page(
        url,
        ("Standard library overview" if lib and landing else title) + (" · Stdlib" if lib else " · Docs"),
        description,
        hero
        + f'<div class="{manual_class}">{side(url, lib)}{toc}<div class="chapter">'
        + ("" if lib else f'<div class="crumb">{bread}</div>')
        + f'{heading_html}{body}<nav class="turn">{around}</nav></div></div>',
        root,
        picture,
        "reference" + (" library guide-outline" if lib else " tutorial" if landing else ""),
    )


def module_panel(title, related):
    if title not in ROWS:
        return (
            "Start with a practical guide when learning a new feature, then keep the module reference open to check argument defaults and resource ownership",
            related or link(PRACTICAL_INDEX, "Practical guides by module")
            + link("/docs/types/", "Built-in types") + link("/examples/", "Examples"),
        )
    return MODULE_TIPS[title], related


def imported(mod):
    return mod != "core" and any(row[2] == "function" for row in ROWS[mod])


def getting_started():
    edition = ""
    if VERSION == "next" and PUBLISHED_VERSION:
        edition = (f'<p class="hint">This walkthrough uses the {SDK_NAME}. '
                   f'If you installed the published SDK, open the '
                   f'{link(f"/docs/{PUBLISHED_VERSION}/", f"Blit {PUBLISHED_VERSION} manual")}.</p>')
    intro = f"""<p class="lesson">Make a small game where the arrow keys move a square. The same frame loop can later update a character, read a controller and draw a level.</p>
    {edition}
    <aside class="plan"><div><strong>What You’ll Do</strong>
    <ul class="ticks"><li>Create a new project</li><li>Add a game script</li><li>Draw a player</li><li>Run the game</li></ul></div>
    <a href="/examples/grove/"><img width="256" height="128" src="/assets/signal.webp" alt="Explore the forest mill example and its LDtk map"></a></aside>
    <h2 id="create-a-project">Create a Project</h2>
    <p><a href="#installation">Install Blit</a>, then create a project from your terminal.</p>
    {code('blit new my_game' + chr(10) + 'cd my_game', "Terminal", "sh")}
    <h2 id="add-game-code">Add Game Code</h2>
    <p>Replace the code in <code>main.bl</code> with this program, then save the file.</p>
    {code((DATA / "move.bl").read_text())}"""
    install_note = ""
    if VERSION == "next" and PUBLISHED_VERSION:
        install_note = f"Published downloads currently come with Blit {PUBLISHED_VERSION}. "
    elif RELEASE_PENDING and PUBLISHED_VERSION:
        install_note = f"For the published SDK, follow the [Blit {PUBLISHED_VERSION} manual](/docs/{PUBLISHED_VERSION}/). "
    development_topics = ""
    if VERSION == "next":
        development_topics = (
            f"See the [{SDK_VERSION} migration guide]({DOC}migration/) "
            f"for [regions]({DOC}language/functions-and-control-flow/#regions), "
            f"[editor snippets and folding]({DOC}editors/#official-snippets-and-folding), "
            f"and [scene startup data]({DOC}interfaces/layered-scenes/#give-a-scene-its-startup-data)."
        )
    steps = md(f"""## Run the Game

Run the game from the folder that contains `main.bl`.

```sh
blit main.bl
```

Hold Left or Right. The orange square moves 120 pixels per second. Close the window to stop the game.

Blit runs the code above the functions once. On each frame, `update` changes the player’s position and `draw` clears the old frame before drawing the new one. Multiplying by `delta`, the time since the previous frame in seconds, keeps the speed steady when the frame rate changes.

Try changing 120 to 240. The square moves twice as fast. If you hold a key long enough it will leave the screen. Hold the opposite key to bring it back, or use [math.clamp]({LIB}math/#clamp) to keep x between 0 and 288.

## Installation

{install_note}[Check Downloads](/downloads/) for your platform. Verify the archive against the release’s SHA-256 checksums, extract the entire directory and put its `bin` folder on your PATH. Keep `share/blit` with the tools. Check the installation in a fresh terminal.

```sh
blit --help
```

To build from the [repository]({GIT}), use CMake 3.22 or later, a C17 compiler and development packages for zlib, Zstandard, ICU and libcurl 8.16 or later. Allow network access for pinned dependencies. Some dependencies require a C++ compiler. [Full build requirements]({DOC}release/build-and-test/).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --config Release --prefix ./sdk
```

Add the absolute path of `sdk/bin` to PATH. Publishing targets include Windows and Linux on x64 and ARM64, and universal macOS. [Platform details]({DOC}publishing/runtime-targets/).

For a quick check without opening a window, save this as `hello.bl` and run `blit hello.bl`.

```blit hello.bl
print("Hello, Blit")
```

## Project structure

Keep your entry point in `main.bl`, game art and sounds in `assets/` and the distribution settings in `blit.project`. Both `blit new` and `blit init` create the same [starter manifest]({DOC}publishing/build-a-game/#start-with-one-entry) when one is missing. A minimal layout looks like this.

```text
my_game/
    main.bl
    assets/
        hero.png
    blit.project
```

[Imports and exports]({DOC}language/imports-and-exports/) explain module paths.

## Editor setup

Install the [editor integration]({DOC}editors/) for diagnostics, completion and debugging. Preview the formatted file, then apply the changes you want to keep.

```sh
blitfmt main.bl
blitfmt --write main.bl
```

## Next steps

Try [drawing an illustration](/examples/first-blit/). Check the entry script before building a standalone game from the project directory.

```sh
blit --check main.bl
blit build
```

A new project's build puts its assets in a separate `.blpk`. Distribute the entire output folder so the launcher, its package and any runtime libraries stay together. [Publishing profiles]({DOC}publishing/build-a-game/#publishing-profiles) control the target and assets.

{development_topics}

## Troubleshooting

Check a script without opening a window. Use the second command for machine-readable errors.

```sh
blit --check main.bl
blit --check --diagnostics=json main.bl
```

- **Command missing?** Reopen the terminal after updating PATH and check the SDK directory.
- **Window creation failed?** Check the display and GPU driver. [Headless tests](/examples/headless-test/) run without a display. Look up compiler and runtime messages in [diagnostics]({DOC}tools/diagnostics/).""")
    manual(
        "/docs/",
        "Your First Game",
        intro + steps,
        "Install the Blit SDK, create a project, draw a square and build your first standalone game.",
        landing=True,
        tip="Run <code>blit --check main.bl</code> to catch mistakes before you open a window.",
        related=link("#project-structure", "Project Structure") + link(DOC + "language/entry-lifecycle/", "The Game Loop")
        + link(LIB + "draw/", "Draw API") + link("/examples/", "Examples"),
    )


def diagnostics():
    result = "<h3>Diagnosing failures</h3><p>Each pair shows a failing case followed by a repair. Environment and tool failures use command or file examples.</p>"
    readings = {
        "BL0001": "Resource conventions", "BL1001": "Programs and bindings",
        "BL1002": "Types and numbers", "BL1003": "Functions and control flow",
        "BL2001": "Types and numbers", "BL2002": "Programs and bindings",
        "BL2003": "Resource conventions", "BL2004": "Resource conventions",
        "BL3001": "Imports and exports", "BL3101": "Diagnostics",
        "BL4001": "Compiled programs", "BL4002": "Compiled programs",
        "BL4101": "Runtime targets", "BL5001": "Errors",
        "BL5002": "Debugger and ownership", "BL5004": "Debugger and ownership",
        "BL5201": "Localization", "BL6001": "Formatting", "BL6003": "Crash reports",
    }
    topics = {title: url for url, (_, title, _) in CHAPTERS.items()}
    for key, (reason, bad, good) in DIAGS.items():
        topic = readings[key]
        result += f'<section class="diagnostic"><h3 id="{key.lower()}">{key}</h3><p>{reason}</p><strong>Problem</strong><pre>{esc(bad)}</pre><strong>Correction</strong><pre>{esc(good)}</pre>{link(topics[topic], topic)}</section>'
    return result + link(DOC + "tools/debugger-and-ownership/", "Debugging and ownership")


def practical_guide_coverage(examples_by_section):
    """Resolve tasks from authored walkthroughs to their actual guide anchors."""
    chapters_by_title = {title: url for url, (_, title, _) in CHAPTERS.items()}
    tasks = {}
    for section, source in examples_by_section.items():
        chapter = chapters_by_title[section.split(" / ", 1)[0]]
        for task in re.split(r"^### ", source, flags=re.M)[1:]:
            title, _, body = task.partition("\n")
            if not re.search(r"^```(?:blit|sh|bash)(?: |$)", body, re.M) or not body.split("```", 1)[0].strip():
                continue
            if title in tasks:
                raise ValueError(f"Ambiguous practical guide task: {title}")
            anchor = html.fragment_fromstring(md(f"### {title}")).get("id")
            tasks[title] = chapter + "#" + anchor
    for line in (DATA / "guide-coverage.txt").read_text().splitlines():
        module, *titles = [part.strip() for part in line.split("|")]
        if module in PRACTICAL_GUIDES or not titles:
            raise ValueError(f"Invalid practical guide coverage: {line}")
        PRACTICAL_GUIDES[module] = [(tasks[title], title) for title in titles]
    if set(PRACTICAL_GUIDES) != modules:
        raise ValueError("Practical guide coverage must include every public module and built-in type")


def practical_index():
    body = ('<h2>Practical guides by module</h2><p>Find a worked task for every public module and '
            'built-in type in the SDK. Each guide explains the task and includes a runnable listing or command.</p>')
    for group, (_, items) in NAV_LIB.items():
        body += f'<h3>{esc(group)} guides</h3><table class="guide-coverage"><thead><tr>'
        body += '<th>Module or type</th><th>Practical guides</th></tr></thead><tbody>'
        for url, name in items:
            guides = "<br>".join(link(href, esc(title)) for href, title in PRACTICAL_GUIDES[name])
            body += f'<tr><td>{link(url, esc(name))}</td><td>{guides}</td></tr>'
        body += "</tbody></table>"
    return body


def guide():
    descriptions = json.loads((DATA / "descriptions.json").read_text())
    lessons = {}
    for section in re.split(r"^## ", (DATA / "lessons.md").read_text(), flags=re.M):
        if section.strip():
            title, introduction, tip = section.strip().split("\n\n")
            if title in lessons:
                raise ValueError(f"Duplicate lesson: {title}")
            lessons[title] = introduction, tip
    examples_by_section = load_examples()
    chapters()
    practical_guide_coverage(examples_by_section)
    getting_started()
    for url, (file, title, source) in CHAPTERS.items():
        if file == "editors":
            source = source.replace(
                "download a matching `blit-vscode.vsix` from the editor extension\nworkflow and verify it against the accompanying SHA-256 manifest.",
                ("install a verified VSIX built for your development SDK." if VERSION == "next" else
                 "download the matching VSIX from [Downloads](/downloads/) and check its SHA-256 hash."),
            )
            if VERSION == "next":
                source = f"This guide covers the {SDK_NAME}. " + source.lstrip()
        if file == "migration":
            source = source.replace("to use compiled image format 3", "to use compiled image format 4")
        if title == "Errors":
            source = source.replace("end\n```\n\nDefers", "end\nprocess()\n```\n\nDefers")
            source = source.replace(
                "score := await delayed_score()",
                "score := await delayed_score()\nprint(score)",
            )
        if title == "Build an expansion":
            source = source.replace(
                "```blit\nimport scene\nimport xpack",
                "### Start a scene from a trusted pack\n\n```blit main.bl\nimport scene\nimport xpack",
            )
        if title == "Programs and bindings":
            source = source.replace(
                "```blit\nhealth := 100",
                "### Assignments and scope\n\n```blit\nhealth := 100",
            )
        if title == "Functions and control flow":
            source = source.replace("for health > 0", "health := 3\nfor health > 0")
        if title in ["Tilemaps", "Pathfinding"]:
            source = (
                "Use the [Arena project](/examples/actors/) for the LDtk listings. Keep its maps, art and player module beside your script.\n\n"
                + source
            )

            def complete(match):
                snippet = match[1]
                if "tilemap.register_entity" in snippet:
                    snippet = (DATA / "actors.bl").read_text()
                elif "tilemap.draw(map," in snippet:
                    snippet = "import canvas\nimport draw\n" + snippet.replace(
                        "tilemap.draw(map,",
                        "target := canvas.create(320, 180)\ndraw.target(target)\ntilemap.draw(map,",
                    ).replace("free(map)", "draw.target(nil)\nfree(target)\nfree(map)")
                elif "map," in snippet and "map :=" not in snippet and "room.map" not in snippet:
                    if "import tilemap" not in snippet:
                        snippet = "import tilemap\n\n" + snippet
                    snippet = (
                        snippet.replace(
                            "import tilemap\n",
                            'import tilemap\nmap := tilemap.load("maps/game.ldtk", level = "Arena")\n',
                        )
                        + "free(map)\n"
                    )
                return "```blit\n" + snippet + "```"

            source = re.sub(r"```blit\n(.*?)```", complete, source, flags=re.S)
        body = md(rewrite(source, file))
        body = illustrate(title, body, examples_by_section)
        if title == "Diagnostics":
            body += diagnostics()
        if title == "Types and numbers":
            body += (
                "<h3>Game value reference</h3><nav>"
                + "".join(link(f"/docs/types/{kind}/", kind) for kind in BUILTIN_GUIDES)
                + "</nav><h3>Practice ownership</h3>"
                + code((DATA / "ownership.bl").read_text(), "ownership.bl")
                + link("/examples/ownership/", "Run the ownership example")
            )
        if title == "Programs and bindings":
            body += md("""### Organize a grid game's entities

In [Beacon Crossing](/examples/grid-entities-main/), players, walkers, guards and signs
live in the same `dict[number, any]` registry. Each owns its own fields and implements
an `update` and a `draw` method. The game can call these methods while the registry owns the entities.
When you remove an entity, free it or give it a new owner.

The shared grid module defines walkable cells and
emits movement requests carrying an entity ID and target cell. One handler checks
adjacency and occupancy before changing a cell. The same checks apply whether
the request came from keyboard input or an NPC. The host disconnects the
handler on exit before freeing the registry.
""")
        if title == "Texture mapping":
            body += (
                "<h3>Using the atlas</h3>"
                + code((DATA / "atlas.bl").read_text(), "atlas.bl")
                + link("/examples/atlas/", "Run the sprite example")
            )
        if title == "Build an expansion":
            body += link("/examples/expansion/", "Build and inspect a complete bonus level pack")
        related = [link(LIB + m + "/", m) for m, pairs in RELATED.items() if (url, title) in pairs]
        examples = list(
            dict.fromkeys(
                link(e, t) for m, pairs in RELATED.items() if (url, title) in pairs for e, t, _ in USES[m]
            )
        )
        if related or examples:
            body += "<h3>Related APIs and examples</h3><nav>" + "".join(related + examples) + "</nav>"
        introduction, tip = lessons.pop(title)
        manual(url, title, body, descriptions.pop(title), introduction=introduction, tip=tip)
    if lessons:
        raise ValueError(f"Unmatched lessons: {list(lessons)}")
    if descriptions:
        raise ValueError(f"Unmatched Docs descriptions: {list(descriptions)}")
    if examples_by_section:
        raise ValueError(f"Unknown Docs sections: {list(examples_by_section)}")
    for lib, nav, where in [(False, NAV_DOC, DOC), (True, NAV_LIB, LIB)]:
        body = "".join(
            f"<h3>{group}</h3><nav>" + "".join(link(u, t) for u, t in items) + "</nav>"
            for group, (_, items) in nav.items()
        )
        if not lib:
            body = practical_index() + "<h2>Browse guide chapters</h2>" + body
        manual(
            where,
            "Full Index" if lib else "Reference index · " + version_label(VERSION),
            body,
            "Browse all "
            + (
                "standard library modules and native methods"
                if lib
                else "language, runtime and publishing guides"
            )
            + (" for development builds of Blit" if VERSION == "next" else " for Blit " + VERSION)
            + ".",
            lib,
        )
    library()


def signature(row):
    mod, name, kind, result, *args = row
    label = sym(mod, name)
    if kind == "constant" and result == "string":
        return f"{label} : string"
    if kind in ("enum", "constant", "field"):
        return f"{label} {' : ' if kind == 'field' else '='} {result}"
    return (
        label
        + "("
        + ", ".join(a.lstrip("?") + ("?" if a.startswith("?") else "") for a in args)
        + ") → "
        + result
    )


def notes_for(mod, name, kind):
    if kind == "enum":
        return ""
    if kind == "constant":
        if mod in {"font", "vec2", "rect", "color"}:
            return NOTES[mod, name]
        return {
            "PI": "Ratio of the circumference of a circle to its diameter.",
            "TAU": "A full turn in radians, equal to twice PI.",
            "E": "Base of the natural logarithm.",
        }[name]
    if mod == "random_generator":
        return NOTES["random", name]
    if mod == "easing":
        if name == "linear":
            return "Clamp progress to the unit interval and return it unchanged within that interval."
        direction = (
            "both ends"
            if name.startswith("in_out")
            else "the start"
            if name.startswith("in_")
            else "the end"
        )
        return f"Clamp progress to 0..1 and apply the {name.split('_')[-1]} easing curve at {direction} of the interval."
    if mod in ("binary", "checked_binary") and (match := re.fullmatch(r"(read|write)_([iuf])(\d+)", name)):
        op, rep, size = match.groups()
        form = {
            "i": "signed integer",
            "u": "unsigned integer",
            "f": "floating-point value",
        }[rep]
        return f"{op.capitalize()} a {size}-bit {form} at the byte offset. " + (
            "The checked buffer tracks field types."
            if mod == "checked_binary"
            else "The full field must fit in the packed byte array."
        )
    note = NOTES.get((mod, name))
    if note:
        return note
    raise ValueError(f"No reference entry for {mod}.{name}")


def library():
    enum_notes = dict(line.split(" ", 1) for line in (DATA / "enum-notes.txt").read_text().splitlines())
    for line in (DATA / "notes.txt").read_text().splitlines():
        if line:
            key, value = line.split(" ", 1)
            NOTES[tuple(key.split(".", 1))] = value
    summaries, listings = quick_examples()
    if set(summaries) != set(ROWS):
        raise ValueError("Check standard library descriptions against the registry")
    guide_sections = [
        section.strip().split("\n", 1)
        for section in re.split(r"^## ", (DATA / "module-guides.md").read_text(), flags=re.M)
        if section.strip()
    ]
    guides = dict(guide_sections)
    if len(guides) != len(guide_sections) or set(guides) != set(ROWS) or not all(guides.values()):
        raise ValueError("Every public module and built-in type needs a guide introduction")
    index = (f'<p>Browse the {SDK_NAME} by module or built-in type. Each reference includes '
             'an example, calls and argument defaults. '
             + link(PRACTICAL_INDEX, "Find practical guides by module") + " for longer examples.</p>")
    for group, (_, items) in NAV_LIB.items():
        index += f'<h3>{esc(group)}</h3><div class="module-directory">'
        index += "".join(
            link(url, f'<strong>{esc(name)}</strong><span>{esc(summaries[name])}</span>')
            for url, name in items
        )
        index += "</div>"
    index += '<h3>Try the library</h3><p>Start with a few common math functions.</p>'
    intro = index + f"""
    <h3 id="clamp"><code>math.clamp(value, minimum, maximum)</code></h3>
    <p>Keep a number inside an inclusive interval.</p>{code((DATA / "limits.bl").read_text(), "limits.bl")}"""
    for key in ["lerp", "sin", "cos", "atan2", "wrap", "remap", "snap"]:
        intro += f'<h3 id="{key}">{link(SYMBOLS["math." + key], "math." + key + "()")}</h3>' + md(
            notes_for("math", key, "function")
        )
    manual(
        "/stdlib/",
        "All modules",
        intro + button(LIB + "math/", "All math functions") + button(LIB, "Browse all modules", True),
        "Explore the Blit standard library. Try math.clamp and math.lerp, then browse graphics, audio, input, tilemaps and native methods.",
        True,
        True,
    )
    for mod, rows in ROWS.items():
        related = "".join(link(u, t) for u, t in RELATED[mod])
        if mod in BUILTIN_GUIDES:
            related += link(f"/docs/types/{mod}/", f"{mod} constructors and methods")
        examples = "".join(link(u, t) for u, t, _ in USES[mod])
        body = md(guides[mod])
        body += ('<h3 id="practical-guides">Practical guides</h3><nav class="module-guides">'
                 + "".join(link(href, esc(title)) for href, title in PRACTICAL_GUIDES[mod])
                 + "</nav>")
        body += '<h3 class="paint" id="quick-example">Quick Example</h3>' + listings[mod]
        groups = defaultdict(list)
        for row in rows:
            groups[row[1].split(".")[0]].append(row)
        index = defaultdict(list)
        details = ""
        for name, items in groups.items():
            kind = items[0][2]
            category = {"static": "Functions", "function": "Functions", "method": "Methods",
                        "constant": "Constants", "enum": "Enums", "field": "Properties"}[kind]
            if kind == "field" and items[0][3] == "signal":
                category = "Signals"
            note = notes_for(mod, name, kind)
            message = md(rewrite(note, "library")) if note else ""
            if any(row[2] == "enum" for row in items):
                message += f'<p class="enum-note">{esc(enum_notes.pop(sym(mod, name)))}</p>'
            brief = html.fragment_fromstring(message, create_parent=True).text_content().split(". ")[0]
            call = name + ("()" if kind in ("method", "function", "static") else "")
            index[category].append(f'<tr><td>{link("#" + slug(name), "<code>" + esc(call) + "</code>")}</td>'
                                   f'<td>{esc(brief.rstrip("."))}.</td></tr>')
            details += (f'<section class="entry" data-symbol="{sym(mod, name)}"><h3 id="{slug(name)}">'
                        + esc(call) + "</h3>" + message)
            forms = CALL_FORMS[mod, name]
            for row in items:
                anchor = f' id="{slug(row[1])}"' if "." in row[1] else ""
                if row[2] in ("method", "static", "function"):
                    label = {"method": "Instance method", "static": "Static function", "function": "Syntax"}
                    details += f'<strong class="paint">{label[row[2]]}</strong>'
                details += f'<code class="signature"{anchor}>{esc(signature(row))}</code>'
                details += parameters(row, forms) + result_help(row)
            if forms:
                details += ('<details class="uses"><summary>Call forms and defaults</summary>'
                            + "".join(f"<p><code>{esc(form)}</code></p>" for form in forms)
                            + "</details>")
            if sym(mod, name) in listings:
                details += '<strong class="paint">Example</strong>' + listings[sym(mod, name)]
            for u, t, source in USES[mod]:
                if any(re.search(r"\b" + re.escape(sym(mod, row[1])) + r"\b", source) for row in items):
                    details += link(u, "In practice · " + t, "practice")
                    break
            details += "</section>"
        for group, rows_html in index.items():
            body += (f'<h3 class="paint" id="index-{slug(group)}">{group}</h3>'
                     '<table><thead><tr><th>Name</th><th>Description</th></tr></thead><tbody>'
                     + "".join(rows_html) + "</tbody></table>")
        body += '<p>A <code>?</code> marks an optional argument. Put positional arguments before named ones.</p>'
        body += '<h3 class="paint" id="details-list">Details</h3>' + details
        if examples:
            body += '<details class="uses"><summary>Examples using this library</summary><nav>' + examples + "</nav></details>"
        body += (
            "<nav>"
            + related
            + link(DOC + "data/resource-conventions/", "Resource lifetime")
            + link(DOC + "language/functions-and-control-flow/", "Named arguments")
            + "</nav>"
        )
        neighbors = next(names.split() for _, names in LIB_GROUPS.values() if mod in names.split())
        if mod == "draw":
            neighbors = ["image", "tilemap", "window"]
        connections = "".join(link(LIB + n + "/", n)
                              for n in [n for n in neighbors if n != mod][:3])
        connections += link("/examples/", "Examples")
        manual(
            LIB + mod + "/",
            mod,
            body,
            f"Blit {mod} reference for {'development builds' if VERSION == 'next' else VERSION}. Look up "
            + ", ".join(sym(mod, row[1]) for row in rows[:3])
            + " and related behavior.",
            True, related=connections,
        )
    if enum_notes:
        raise ValueError(f"Unknown enum groups: {list(enum_notes)}")
