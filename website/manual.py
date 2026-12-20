"""Turn public SDK chapters and the native catalog into versioned manuals."""

import json
import re
from collections import defaultdict
from html import escape as esc

from lxml import html

from examples import EXAMPLES, USES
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
    SDK_VERSION,
    SYMBOLS,
    VERSION,
    banner,
    button,
    code,
    icon,
    link,
    md,
    modules,
    page,
    slug,
    sym,
    version_label,
)

GROUPS = {
    "language": ("Language", "code-xml"),
    "tools": ("Runtime & tools", "layers"),
    "graphics": ("Graphics", "image"),
    "audio": ("Audio", "volume-2"),
    "input": ("Input", "gamepad-2"),
    "worlds": ("Physics & maps", "box"),
    "interfaces": ("UI & text", "app-window-mac"),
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
    "Vector": ("crosshair", "vec2 rect color geometry"),
    "Graphics": (
        "image",
        "window monitor draw image blit canvas camera font animation tween particles patch ninepatch",
    ),
    "Audio": ("volume-2", "audio"),
    "Input": ("gamepad-2", "input"),
    "Tilemap": ("grid-3x3", "tilemap tile_room grid spatial pathfinding physics"),
    "Interface": ("app-window-mac", "ui ui_node scene locale text"),
    "Networking": ("network", "net tcp udp socket rpc http ws steam"),
    "Utility": (
        "wrench",
        "path fs resource archive binary checked_binary json compress xpack date time system test runtime debug",
    ),
}
CHAPTERS = {}
LOOKUP = {}
RELATED = defaultdict(list)
NAV_DOC = {t: (i, []) for t, i in GROUPS.values()}
NAV_LIB = {}
ROWS = defaultdict(list)
for row in CATALOG:
    ROWS[row[0]].append(row)
for title, (ic, names) in LIB_GROUPS.items():
    NAV_LIB[title] = (ic, [(LIB + n + "/", n) for n in names.split()])
assert {n for _, names in LIB_GROUPS.values() for n in names.split()} == modules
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
    "BL3001": (
        "The requested module cannot be resolved.",
        "import missing_module",
        "import math\nprint(math.PI)",
    ),
    "BL3101": (
        "A literal path supplied to a local-only API does not exist.",
        'ui.read_blueprint("assets/missing.ui")',
        "Select the existing blueprint path from the editor's path suggestions.",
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
        "A runtime operation such as a bounds check failed.",
        "a := [7]\nprint(a[1])",
        "a := [7]\nprint(a[0])\nfree(a)",
    ),
    "BL5002": (
        "A collection or handle survived normal shutdown.",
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
        "interfaces": "Retained UI|Fonts and text|Localization|Text|Layered scenes",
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
        "ui_node": "ui",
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


def collect_notes(source, current):
    # Keep the documented call forms alongside the compiler type table.
    # Include named arguments, default values and collection overloads.
    prose = re.sub(r"```.*?```", "", source, flags=re.S)
    for raw in re.findall(r"`([^`]+)`", prose):
        call = " ".join(raw.split()).split(" -> ")[0]
        match = re.fullmatch(r"(?:(\w+)\.)?(\w+)\((.*)\)", call)
        if not match:
            continue
        module = match[1] or current[0]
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
        if call not in CALL_FORMS[key]:
            CALL_FORMS[key].append(call)
    for line in source.splitlines():
        if not line.startswith("| `"):
            continue
        cols = line.strip("|").split("|")
        if len(cols) != 2:
            continue
        for mod, fn in re.findall(r"(?:(\w+)\.)?(\w+)\(", cols[0]):
            mod = "checked_binary" if mod == "buffer" else mod or current[0]
            if sym(mod, fn) in SYMBOLS:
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
        else:
            href = LOOKUP[href]
        return "](" + href + ")"

    return re.sub(r"(?<!\barray\[byte)\]\(((?:\.\./|#|[a-z]+\.md)[^)]*)\)", fix, source)


def side(url, lib):
    root = "/stdlib/" if lib else "/docs/"
    name = "Overview" if lib else "Getting Started"
    nav = NAV_LIB if lib else NAV_DOC
    active = "selected" if url in (root, LIB, DOC) else ""
    links = link(root, icon("layers" if lib else "book-open") + name, active)
    for group, (ic, items) in nav.items():
        current = any(u == url for u, _ in items)
        children = "".join(link(u, esc(t), "selected" if u == url else "") for u, t in items)
        links += f'<details data-group="{root + slug(group)}" {"open" if current else ""}><summary>{icon(ic)}{group}</summary>{children}</details>'
    return f"""<details class="contents"><summary>Browse {SECTION_TITLES[root]}</summary>
    <nav aria-label="Chapters">{links}<a class="find" href="/search/">{icon("search")} Search <kbd>/</kbd></a></nav></details>"""


def manual(url, title, body, description, lib=False, landing=False):
    root = "/stdlib/" if lib else "/docs/"
    picture = "toolbox" if lib else "books"
    subtitle = (
        "A standard library for everyday<br>game development."
        if lib
        else "Documentation for the Blit language,<br>tools and game framework."
    )
    hero = banner(SECTION_TITLES[root], subtitle, picture)
    tree = html.fragment_fromstring(body, create_parent="article")
    jumps = []
    for el in tree.xpath(".//h2|.//h3|.//h4"):
        name = el.text_content().strip()
        if not el.get("id"):
            el.set("id", slug(name))
        if lib and landing:
            name = name.split(".")[-1].split("(")[0] + "()"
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
    toc = ""
    if len(jumps) > 1:
        toc = (
            f'<details class="onpage paper"><summary class="paint">{"math" if lib and landing else "In this section"}</summary><nav aria-label="On this page">'
            + "".join(jumps)
            + "</nav></details>"
        )
    ordered = [(root, "Overview" if lib else "Getting Started")] + [
        it for _, items in (NAV_LIB if lib else NAV_DOC).values() for it in items
    ]
    idx = next((i for i, (u, t) in enumerate(ordered) if u == url), 0)
    around = (link(ordered[idx - 1][0], "← " + ordered[idx - 1][1]) if idx else "") + (
        link(ordered[idx + 1][0], ordered[idx + 1][1] + " →") if idx + 1 < len(ordered) else ""
    )
    bread = link("/", "Blit") + " / " + link(root, SECTION_TITLES[root]) + f" / {version_label(VERSION)}"
    if VERSION == "next":
        stable = link(root + SDK_VERSION + "/", f"Blit {SDK_VERSION}")
        body = f'<p class="hint">Development documentation for the unreleased SDK. Current release documentation is available for {stable}.</p>' + body
    page(
        url,
        ("Standard library overview" if lib and landing else title) + (" · Stdlib" if lib else " · Docs"),
        description,
        hero
        + f'<div class="manual">{side(url, lib)}{toc}<div class="chapter">'
        + ("" if landing else f'<div class="crumb">{bread}</div>')
        + f'<h2 class="chapter-title">{esc(title)}</h2>{body}<nav class="turn">{around}</nav></div></div>',
        root,
        picture,
        "reference" + (" library" if lib else ""),
    )


def getting_started():
    intro = f"""<p class="slash">Install Blit and build your first game.</p>{code((DATA / "first-game.bl").read_text())}"""
    steps = md(f"""## Installation

[Check Downloads](/downloads/) for your platform. Verify the archive against the release’s SHA-256 checksums, extract the entire directory and put its `bin` folder on your PATH. Keep `share/blit` with the tools. Check the installation in a fresh terminal.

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

## Your first game

Create a starter project. Run these commands in a terminal. Use the arrow keys to move the marker and Escape to close the window.

```sh
blit new "My Game"
cd "My Game"
blit main.bl
```

Replace `main.bl` with the listing above and run it again. You should see a coral square on a dark background. Blit calls `draw()` and presents the result on each frame. For a terminal-only program, save the following as `hello.bl` and run `blit hello.bl`.

```blit hello.bl
print("Hello, Blit")
```

## Project structure

Keep your entry point in `main.bl`, game art and sounds in `assets/` and the distribution settings in `blit.project`. A minimal layout looks like this.

```text
My Game/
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

Distribute the launcher together with the files beside it. [Publishing profiles]({DOC}publishing/build-a-game/#publishing-profiles) control the target and assets.

## Troubleshooting

Check a script without opening a window. Use the second command for machine-readable errors.

```sh
blit --check main.bl
blit --check --diagnostics=json main.bl
```

- **Command missing** — Reopen the terminal after updating PATH and check the SDK directory.
- **Window creation failed** — Check the display and GPU driver. [Headless tests](/examples/headless-test/) run without a display. Look up compiler and runtime messages in [diagnostics]({DOC}tools/diagnostics/).""")
    manual(
        "/docs/",
        "Getting Started",
        intro + steps,
        "Install the Blit SDK, create a project, draw a square and build your first standalone game.",
        landing=True,
    )


def diagnostics():
    result = "<h3>Diagnosing failures</h3><p>Each pair shows a failing case followed by a repair. Environment and tool failures use command or file examples.</p>"
    readings = {
        "BL0001": "Resource conventions", "BL1001": "Programs and bindings",
        "BL1002": "Types and numbers", "BL1003": "Functions and control flow",
        "BL2001": "Types and numbers", "BL2002": "Programs and bindings",
        "BL2003": "Resource conventions", "BL3001": "Imports and exports", "BL3101": "Diagnostics",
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


def guide():
    descriptions = json.loads((DATA / "descriptions.json").read_text())
    examples_by_section = load_examples()
    chapters()
    getting_started()
    for url, (file, title, source) in CHAPTERS.items():
        if file == "editors":
            source = source.replace(
                "from the `blit-vscode-extension` artifact in the\neditor extension workflow. The artifact also contains a SHA-256 manifest.",
                "from [Downloads](/downloads/). Compare its SHA-256 hash with the release manifest.",
            )
        if file == "migration":
            source = source.replace("to use compiled image format 3", "to use compiled image format 4")
        if title == "Retained UI":
            source = source.replace("free(theme)\n```", "free(theme)\nfree(root)\n```")
        if title == "Errors":
            source = source.replace("end\n```\n\nDefers", "end\nprocess()\n```\n\nDefers")
            source = source.replace(
                "score := await delayed_score()",
                "score := await delayed_score()\nprint(score)",
            )
        if title == "Build an expansion":
            source = source.replace(
                "```blit\nimport xpack",
                "### Start a scene from a trusted pack\n\n```blit main.bl\nimport scene\nimport xpack",
            ).replace('level.bl")\n```', 'level.bl")\nscene.flush()\n```')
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
an `update` and a `draw` method. The game takes a borrow of each entry as it dispatches
the methods. Removing an entity transfers ownership back to the caller, which frees it.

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
        manual(url, title, body, descriptions.pop(title))
    if descriptions:
        raise ValueError(f"Unmatched Docs descriptions: {list(descriptions)}")
    if examples_by_section:
        raise ValueError(f"Unknown Docs sections: {list(examples_by_section)}")
    for lib, nav, where in [(False, NAV_DOC, DOC), (True, NAV_LIB, LIB)]:
        body = "".join(
            f"<h3>{group}</h3><nav>" + "".join(link(u, t) for u, t in items) + "</nav>"
            for group, (_, items) in nav.items()
        )
        manual(
            where,
            "Reference index · " + version_label(VERSION),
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
        if mod == "font":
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
    if not note and mod == "ui_node":
        note = NOTES.get(("ui", name))
    if note:
        return note
    raise ValueError(f"No reference entry for {mod}.{name}")


def library():
    enum_notes = dict(line.split(" ", 1) for line in (DATA / "enum-notes.txt").read_text().splitlines())
    for line in (DATA / "notes.txt").read_text().splitlines():
        if line:
            key, value = line.split(" ", 1)
            NOTES[tuple(key.split(".", 1))] = value
    intro = f"""<p class="slash">Common math functions and utilities.</p>
    <h3 id="clamp"><code>math.clamp(value, minimum, maximum)</code></h3>
    <p>Keep a number inside an inclusive interval.</p>{code((DATA / "limits.bl").read_text(), "limits.bl")}"""
    for key in ["lerp", "sin", "cos", "atan2", "wrap", "remap", "snap"]:
        intro += f'<h3 id="{key}">{link(SYMBOLS["math." + key], "math." + key + "()")}</h3>' + md(
            notes_for("math", key, "function")
        )
    manual(
        "/stdlib/",
        "math",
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
        imports = any(row[2] == "function" for row in rows) and mod != "core"
        how = (
            f"<code>import {mod}</code>"
            if imports
            else "Available without an import."
            if mod == "core"
            else "Call static functions on the type name and instance members on a value."
            if any(row[2] == "static" for row in rows)
            else "Call these members on a value of this type."
        )
        body = f'<p class="slash">{how}</p><nav>{related}</nav>'
        body += '<p class="hint">A trailing <code>?</code> marks an optional parameter. Supply positional arguments before named ones. The linked manual covers defaults, restrictions and resource lifetimes.</p>'
        if mod == "steam":
            body += (
                "<p>Live services require the optional Steamworks bridge and an authorized application.</p>"
            )
        if mod == "locale":
            body += "<p>Requires an SDK built with locale support.</p>"
        if examples:
            body += (
                '<details class="uses"><summary>Examples using this library</summary><nav>'
                + examples
                + "</nav></details>"
            )
        groups = defaultdict(list)
        for row in rows:
            groups[row[1].split(".")[0]].append(row)
        for name, items in groups.items():
            kind = items[0][2]
            body += (
                f'<section class="entry" data-symbol="{sym(mod, name)}"><h3 id="{slug(name)}">{name}'
                + ("()" if kind in ("method", "function", "static") else "")
                + "</h3>"
            )
            for row in items:
                anchor = f' id="{slug(row[1])}"' if "." in row[1] else ""
                if row[2] == "static":
                    body += '<p>Static function</p>'
                elif row[2] == "method" and any(item[2] == "static" for item in items):
                    body += '<p>Instance method</p>'
                body += f'<code class="signature"{anchor}>{esc(signature(row))}</code>'
            forms = CALL_FORMS[mod, name]
            if forms:
                body += (
                    '<details class="uses"><summary>Documented call forms</summary>'
                    + "".join(f"<p><code>{esc(form)}</code></p>" for form in forms)
                    + "</details>"
                )
            note = notes_for(mod, name, kind)
            if note:
                body += md(rewrite(note, "library"))
            if any(row[2] == "enum" for row in items):
                body += f'<p class="enum-note">{esc(enum_notes.pop(sym(mod, name)))}</p>'
            for u, t, source in USES[mod]:
                if any(re.search(r"\b" + re.escape(sym(mod, row[1])) + r"\b", source) for row in items):
                    body += link(u, "In practice · " + t, "practice")
                    break
            body += "</section>"
        body += (
            "<nav>"
            + related
            + link(DOC + "data/resource-conventions/", "Resource lifetime")
            + link(DOC + "language/functions-and-control-flow/", "Named arguments")
            + "</nav>"
        )
        manual(
            LIB + mod + "/",
            mod,
            body,
            f"Blit {mod} reference for {'development builds' if VERSION == 'next' else VERSION}. Look up "
            + ", ".join(sym(mod, row[1]) for row in rows[:3])
            + " and related behavior.",
            True,
        )
    if enum_notes:
        raise ValueError(f"Unknown enum groups: {list(enum_notes)}")
