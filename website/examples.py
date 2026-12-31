import re
from collections import defaultdict
from shutil import copyfile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from ui import (
    DATA,
    DOC,
    LIB,
    OUT,
    ROOT,
    button,
    coastal_hero,
    code,
    link,
    modules,
    page,
    slug,
)

# Each project is packaged from its own allowlist, including its imported modules.
PROJECTS = {
    "Getting started": [
        (
            "first-blit",
            "Draw an illustration",
            "The script loads the hilltop illustration once and draws the same image on every frame. Its exit callback releases the image when the window closes.",
            "hilltop",
            300,
            216,
        ),
        (
            "foundation",
            "Scoring a round",
            "Call a function with named arguments and print the total and whole points per turn.",
        ),
        (
            "first-game",
            "Your first window",
            "The smallest drawing loop opens a window once, then clears and paints its logical surface in the draw callback.",
        ),
        (
            "limits",
            "Clamp and interpolate",
            "Cap health at 100 and print the halfway point between 0 and 64.",
        ),
        (
            "window",
            "Logical pixels",
            "A circle moves for three seconds in logical coordinates. Resize the window to see how the viewport fits the same drawing surface.",
            "window",
            640,
            480,
        ),
    ],
    "Language and data": [
        (
            "ownership",
            "Move an owned array",
            "Follow one coin stack as responsibility for releasing it moves from a binding to a collection and back out. It stays live after the old container is freed.",
        ),
        (
            "expansion",
            "Build an expansion",
            "Package a bonus level with Blit and inspect the resulting XPack to check its metadata before loading it into a game.",
        ),
        (
            "collections",
            "Sort and search",
            "Sort scores with a comparison function, find a score by predicate and inspect the keys in a player dictionary.",
        ),
        (
            "events",
            "Signals and closures",
            "A listener closure keeps a running score across two emissions. The coroutine waits between them, and the same listener prints 10 and 15.",
        ),
        (
            "checked_binary",
            "Checked packets",
            "Write two integers and text into a buffer. Inspect their layout and read back 9 and Blit.",
        ),
        (
            "save",
            "Save a checkpoint",
            "Write progress.bls in the project folder, read it back and print the restored score. Each run replaces this demo save.",
        ),
        (
            "text",
            "Unicode and font metrics",
            "Trim and join labels, compare Straße with STRASSE and check the default font’s metrics.",
        ),
        (
            "headless.test",
            "Headless tests",
            "Check a paused timer and independent random streams without opening a window.",
        ),
    ],
    "Graphics and sound": [
        (
            "grove",
            "A forest mill in LDtk",
            "Read the stream from an IntGrid layer, then place scenery from a separate entity layer. Run the example and open signal.webp to see the result.",
            "signal", 256, 128,
        ),
        ("road", "A Mode 7 road", "Project a striped texture into the distance. Run the example to save the scene as road.webp.", "road", 320, 144),
        (
            "atlas",
            "Draw a sprite slice",
            "Draw one eligible image slice eight times on a canvas. Open the exported tiles.png to see the row. Atlas placement is automatic and depends on the device.",
        ),
        (
            "blit_showcase",
            "Texture effects",
            "See Mode 7, masks, palette changes and texture deformation in one animated scene.",
            "blit_showcase",
            800,
            450,
        ),
        (
            "scene_callbacks/main",
            "Host and round scores",
            "Compare a bound method with a call on the scene’s copy. After the first round the host has 25 points and the round has 12. After replacement the scores are 30 and 27. Requires Blit 0.4.0 or later.",
        ),
        (
            "scene_transitions",
            "Scene transitions",
            "Use Left and Right to choose one of eight transitions between canvases. Press Space to reverse direction.",
            "scene_transitions",
            864,
            500,
        ),
        (
            "particle_stress",
            "Particle stress",
            "Render 100,000 particles from shared images and animations. Press Space for a burst with trails.",
            "particle_stress",
            960,
            540,
        ),
        (
            "audio_routing",
            "Audio routing",
            "Crossfade between two voices on the Music bus while a separate Chimes bus plays a cue. Offline mode lets the mixer run without a sound device.",
        ),
        (
            "preloading",
            "Preload a sound",
            "A preload batch prepares the included FLAC while the script waits on scheduler turns. The program takes the sound out of the batch before reading its duration.",
        ),
        (
            "watch",
            "Reload a texture",
            "A loose asset watch lets you preview artwork while the source project runs. Replace hill.webp with another 300 × 216 WebP while the window is open to see the update.",
        ),
    ],
    "Worlds and interfaces": [
        (
            "actors",
            "Load a map and create actors",
            "The Arena map supplies Spawn positions and data. A registered factory turns those records into gameplay actors that have their own state.",
        ),
        (
            "grid_queries",
            "Trace a grid",
            "List the cells along a line and report where the ray hits a tile.",
        ),
        ("spatial_queries", "Spatial queries", "Index enemy bounds by ID and query the current view. The result narrows down which actors to check without making the index their owner."),
        (
            "physics_sandbox",
            "Physics sandbox",
            "Move the capsule with the pointer. Inspect contact geometry and moving platforms.",
            "physics_sandbox",
            800,
            450,
        ),
        (
            "observatory",
            "Observatory Console",
            "Edit the target and start a scan. Press F6 to change languages. This version requires a locale-enabled SDK.",
            "observatory",
            920,
            540,
        ),
    ],
    "Complete games": [
        (
            "ferry/main",
            "Island Ferry",
            "Press Space to sail between Sunrise Point and Lantern Bay. A curtain covers the crossing while the next island loads. Press Escape to quit. Requires Blit 0.4.0 or later.",
        ),
        (
            "tidelight/main",
            "Tidelight Survey",
            "Explore with the arrow keys or WASD. Collect three samples and follow the minimap to the eastern relay. Press I to move supplies between the depot and your pack.",
        ),
        (
            "grid_entities/main",
            "Beacon Crossing",
            "Use the arrow keys to cross the grid. The player, walkers, guard and sign share one registry. Named dictionary receiver methods handle movement for the actors.",
        ),
        (
            "platformer",
            "Signal Ridge",
            "Move with the arrows or A and D. Jump with Space, collect three beacons and reach the relay on an imported course.",
            "signal-ridge",
            960,
            576,
        ),
        (
            "isometric",
            "Lantern Courier",
            "Click streets and lit markers to route the courier using weighted A*. Deliver three parcels. Press R to restart.",
            "isometric",
            960,
            600,
        ),
        (
            "mine/main",
            "Switchback Mine",
            "Walk with the arrow keys, hold Space to dig and press E at the lift to stream the next LDtk room.",
            "switchback-mine",
            768,
            480,
        ),
    ],
    "Networking": [
        (
            "multiplayer/rpc",
            "Loopback RPC",
            "Send a request to a local ENet peer and print the reply. Local networking must be available.",
        ),
        (
            "multiplayer/server",
            "Relay Circuit server",
            "Start the local game server first. Keep it running while two clients connect on loopback port 47018.",
        ),
        (
            "multiplayer/client",
            "Relay Circuit client",
            "Start the included server in a separate terminal. Launch two clients and use the arrow keys to carry three charges to the gold relay.",
        ),
        (
            "multiplayer/steam_lobbies",
            "Steam lobby search",
            "Search up to eight lobbies with the Steamworks bridge, a running client and an authorized app. Without the bridge, the example prints an initialization error.",
        ),
    ],
}
EXTRA = {
    "ferry/main": ["blit.project", "crossing.bl", "curtain.bl", "island.bl", "dawn.svg", "dusk.svg"],
    "tidelight/main": ["blit.project", "inventory.bl", "README.md"],
    "scene_callbacks/main": ["round.bl", "score.bl", "blit.project"],
    "grove": ["grove.ldtk"],
    "grid_entities/main": ["actors.bl", "grid.bl", "blit.project", "README.md"],
    "mine/main": ["miner.bl", "assets/mine.ldtk"],
    "observatory": ["assets/observatory-en.json", "assets/observatory-fr.json"],
    "platformer": ["assets/signal-ridge.ldtk"],
    "first-blit": ["hill.webp"],
    "multiplayer/server": ["rules.bl", "client.bl"],
    "multiplayer/client": ["rules.bl", "server.bl"],
}
ARGS = {"preloading": " -- bands.flac", "audio_routing": " -- --offline"}
EXAMPLES = {}
USES = defaultdict(list)


def files(key):
    source = ROOT / "examples" / f"{key}.bl"
    if key == "first-blit":
        source = DATA / "first-blit/main.bl"
    elif not source.exists():
        source = DATA / f"{key}.bl"
    paths = {source.name: source}
    paths.update({name: source.parent / name for name in EXTRA.get(key, [])})
    if key == "preloading":
        paths["bands.flac"] = ROOT / "tests/fixtures/audio/bands.flac"
    if key == "watch":
        paths["hill.webp"] = DATA / "first-blit/hill.webp"
    if key == "actors":
        paths["player.bl"] = DATA / "player.bl"
        for level in ("game.ldtk", "levels/Arena.ldtkl"):
            paths["maps/" + level] = ROOT / "tests/fixtures/tilemaps" / level
        for image in ("colors.png", "blue.png"):
            paths["maps/art/" + image] = DATA / image
    if key == "expansion":
        for asset in ("bonus/xpack.json", "bonus/assets/summit.json"):
            paths[asset] = DATA / asset
    paths["LICENSE"] = ROOT / "LICENSE"
    return paths


WEB_FILES = (
    "index.html", "blit-web.css", "blit-web.js", "blit-player.js", "blit-player.wasm",
    "blit-unicode.dat.gz", "game.json", "game.blpk", "LICENSES.txt",
)


def copy_browser_game(packages, name):
    if packages is None or not (packages / name).is_dir():
        return ""
    package = packages / name
    if not all((package / file).is_file() for file in WEB_FILES):
        raise ValueError(f"Incomplete browser game: {package}")
    destination = OUT / "play" / name
    destination.mkdir(parents=True)
    for file in WEB_FILES:
        copyfile(package / file, destination / file)
    return f"/play/{name}/"


def showcase_filters(playable):
    choices = [("all", "All Projects"), ("game", "Games"), ("demo", "Engine Demos")]
    if playable:
        choices.append(("browser", "Play in Browser"))
    controls = "".join(
        f'<button type="button" class="btn outline" data-filter="{key}" '
        f'aria-pressed="{str(key == "all").lower()}">{label}</button>'
        for key, label in choices
    )
    return f'<div class="hero-controls" role="group" aria-label="Filter showcase projects" data-showcase-filters hidden>{controls}</div>'


def samples(browser_games=None):
    shortcuts = "".join(
        link("#" + slug(group), group, "btn outline") for group in PROJECTS
    )
    index = coastal_hero(
        "Examples",
        "Learn Blit through small, runnable examples. Start with the basics, explore individual engine features or build a complete game.",
        f'<div class="hero-controls" role="group" aria-label="Example categories">{shortcuts}</div>',
    )
    showcase = []
    playable = False
    (OUT / "source").mkdir()
    for group, projects in PROJECTS.items():
        index += f'<h2 id="{slug(group)}">{group}</h2><div class="samples">'
        for key, title, desc, *shot in projects:
            name = slug(key)
            url = "/examples/" + name + "/"
            EXAMPLES[key] = url
            pack = files(key)
            filename = next(iter(pack))
            source = pack[filename].read_text()
            for module in re.findall(r"^import (\w+)", source, re.M):
                if module in modules:
                    USES[module].append((url, title, source))
            path = f"/source/{name}.zip"
            with ZipFile(OUT / path[1:], "w") as archive:
                for file, src in pack.items():
                    archive.writestr(ZipInfo(file), src.read_bytes(), compress_type=ZIP_DEFLATED)
            image = ""
            if shot:
                image = f'<img width="{shot[1]}" height="{shot[2]}" loading="lazy" src="/assets/{shot[0]}.webp" alt="{title} running in Blit">'
            card = f"<h3>{title}</h3><p>{desc}</p>"
            index += link(url, image + card)
            if shot and key not in ["first-blit", "window"]:
                kind = "game" if group == "Complete games" else "demo"
                play = copy_browser_game(browser_games, name)
                playable |= bool(play)
                play_link = button(play, "Play in Browser") if play else ""
                source_link = button(url, "View source", secondary=bool(play))
                showcase.append(
                    f'<article class="showcase ruled" data-project-kind="{kind}"'
                    + (' data-browser-game' if play else '')
                    + f'>{image}<div><h2>{title}</h2><p>{desc}</p><p>Blit project · Source included</p>'
                    + f'<div class="showcase-actions">{play_link}{source_link}</div></div></article>'
                )
            run = "blit " + ("test " if key == "headless.test" else "") + filename + ARGS.get(key, "")
            setup = ""
            if key == "expansion":
                setup = (
                    "<p>Run <code>blit build --xpack</code> in the <code>bonus</code> directory. "
                    "Copy the file at the printed path beside <code>expansion.bl</code> as "
                    "<code>bonus.xpack</code>, then return to the extracted folder.</p>"
                )
            level = (
                "Beginner"
                if group == "Getting started"
                else "Advanced"
                if group in ("Networking", "Complete games")
                else "Intermediate"
            )
            content = (
                coastal_hero("Examples", group)
                + f"""<article class="reading">
            {link("/examples/#" + slug(group), group)} · {level}<h2>{title}</h2><p>{desc}</p>
            {image}{button(path, "Download source")}<h3>Run the example</h3>
            <p>{link("/docs/", "Set up Blit")}, extract the archive and open a terminal in the extracted folder.
            Keep the relative paths in the archive so imports and asset loaders resolve from the project folder.</p>
            <p><code>{", ".join(pack)}</code></p>
            {setup}{code(run, "Terminal", "sh")}<h3>Source</h3>"""
            )
            for file, p in pack.items():
                if file.endswith(".bl"):
                    content += code(p.read_text(), file)
            content += "<h3>Related reading</h3><nav>" + link(
                DOC + "language/entry-lifecycle/", "Entry lifecycle"
            )
            for m in dict.fromkeys(re.findall(r"^import (\w+)", source, re.M)):
                if m in modules:
                    content += link(LIB + m + "/", m)
            content += "</nav></article>"
            page(url, title + " example", desc, content, "/examples/", "gamepad", "example")
        index += "</div>"
    page(
        "/examples/",
        "Blit examples",
        "Download complete Blit programs with assets, source, controls and run commands. Explore rendering, audio, input and multiplayer.",
        index,
        picture="gamepad",
        cls="examples",
    )
    page(
        "/showcase/",
        "Made with Blit",
        "See Signal Ridge, Lantern Courier, Switchback Mine and more real games and demonstrations from the Blit project.",
        coastal_hero(
            "Showcase",
            "See how Blit projects put maps, rendering and gameplay together. Each project links to its source and run instructions.",
            showcase_filters(playable),
        ) + "".join(showcase),
        picture="ridge",
    )
