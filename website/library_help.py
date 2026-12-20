"""Presentation helpers for the SDK catalog and the manual's worked examples."""

import re
from html import escape as esc

from lxml import html

from ui import DATA, DOC, PAGES, code, link


def quick_examples():
    topics = {}
    for line in (DATA / "modules.txt").read_text().splitlines():
        name, anchor, summary = line.split(" ", 2)
        topics[name] = anchor, summary
    examples = {}
    for part in (DATA / "quick.md").read_text().split("## "):
        if part.strip():
            name, source = part.split("\n", 1)
            examples[name] = code(source.split("```blit\n")[1].split("```")[0], name + ".bl")
    # Use the exact runnable listing from the chapter, including its API links.
    by_anchor = {}
    for url, (_, _, body, *_) in PAGES.items():
        if not url.startswith(DOC):
            continue
        tree = html.fragment_fromstring(body, create_parent=True)
        for block in tree.xpath('.//article//pre[@aria-label="blit source"]'):
            ids = block.xpath('preceding::*[self::h2 or self::h3 or self::h4][1]/@id')
            if ids:
                by_anchor.setdefault(ids[0], []).append((url, block))
    for name, (anchor, _) in topics.items():
        if anchor == "-":
            continue
        (url, block), = by_anchor[anchor]
        examples[name] = code(block.text_content(), name + ".bl")
        if name in {"ws", "http", "tile_room", "audio", "test"}:
            examples[name] = (link(url + "#" + anchor, "Setup and files for this example", "practice")
                              + examples[name])
    return {mod: summary for mod, (_, summary) in topics.items()}, examples


# Shared descriptions can be narrowed to a module or a single function.
PARAMETERS = {}
for line in (DATA / "parameters.txt").read_text().splitlines():
    term, description = line.split(" ", 1)
    if term in PARAMETERS:
        raise ValueError(f"Duplicate parameter description: {term}")
    PARAMETERS[term] = esc(description)


def parameters(row, forms):
    mod, name, _, _, *args = row
    if not args:
        return ""
    cells = []
    for arg in args:
        key, _, kind = arg.lstrip("?").partition(" : ")
        group = "ui" if mod == "ui_node" else mod
        help_text = (PARAMETERS.get(f"{group}.{name}.{key}")
                     or PARAMETERS.get(f"{group}.{key}") or PARAMETERS.get(key))
        if not help_text:
            raise ValueError(f"Describe the parameter {mod}.{name}.{key}")
        optional = ""
        if arg.startswith("?"):
            values = {value for form in forms for value in re.findall(
                rf'\b{re.escape(key)}(?: : [\w.\[\]]+)? = ("[^"]*"|\w+\([^()]*\)|[^,) ]+)', form)}
            if len(values) == 1:
                value = values.pop()
                optional = "Optional." if value == "omitted" else f'Default <code>{esc(value)}</code>.'
            else:
                optional = "Optional."
        detail = f"{help_text} {optional}".rstrip()
        cells.append(f"<tr><td><code>{esc(key)}</code></td><td>{esc(kind or 'any')}</td><td>{detail}</td></tr>")
    return ('<strong class="paint">Parameters</strong><table><thead><tr><th>Name</th><th>Type</th>'
            '<th>Description</th></tr></thead><tbody>' + "".join(cells) + "</tbody></table>")


OWNED_RESOURCES = set("""
    animation animator archive camera canvas checked_binary file font http_request image
    net_host particle_emitter path_grid physics_body physics_joint physics_world preload_batch
    random_generator room_stream socket_handle sound spatial_index tile_collision tile_world
    tilemap timer tween ui_blueprint ui_theme websocket
""".split())

OPTIONAL_RESOURCES = {
    ("archive", "info"), ("fs", "info"), ("http", "poll"), ("locale", "font"),
    ("physics", "cast_capsule"), ("physics", "cast_circle"), ("physics", "cast_rect"),
    ("physics", "raycast"), ("resource", "take_preloaded"), ("steam", "cloud_read"),
    ("system", "battery"), ("tcp", "accept"), ("tcp", "receive"),
    ("tilemap", "background_image"), ("tilemap", "raycast"), ("udp", "receive"),
    ("ui", "collection_drop_target"), ("ui", "item_row"), ("ui", "tree_drop_target"),
    ("ws", "receive"),
}


def result_help(row):
    mod, name, kind, result, *_ = row
    if kind not in ("function", "static", "method"):
        return ""
    if result == "void":
        return ""
    text = ""
    if mod == "grid" and result == "array":
        text = ("Free a new array when finished. If you pass <code>output</code>, the result "
                "borrows that array. Free the original only once.")
    elif mod == "tilemap" and name == "loaded_room":
        text = "A room belongs to the stream. If it is not loaded, you get <code>nil</code>."
    elif result == "signal":
        text = "Borrow this signal while its source is alive. Do not free it separately."
    elif result == "voice":
        text = "Playback ends on completion or stop. The voice then expires."
    elif result == "tile_room":
        text = "The stream owns the room. Use it only while it is loaded."
    elif result == "ui_node":
        text = "Free an independent node when finished. Once attached, its parent owns it."
    elif result == "scene_instance" or (mod == "scene" and name in {"current", "get"}):
        text = "The scene manager owns the instance. Use <code>scene.remove()</code> to unload it."
    elif result == "net_peer":
        text = "The connection owns this handle. It expires on disconnect."
    elif result == "any" and mod in ("ui", "ui_node") and name in {
        "find", "child", "parent", "focused", "get_tooltip", "pick"
    }:
        text = "If a node is found, it belongs to the interface. Do not free it separately."
    elif result == "any" and (mod, name) in OPTIONAL_RESOURCES:
        text = "If the result is not <code>nil</code>, call <code>free()</code> when finished."
    elif result in OWNED_RESOURCES:
        text = "Call <code>free()</code> on this resource when you finish using it."
    elif result in ("array", "dict"):
        text = "Release the returned collection with <code>free()</code> when you finish using it."
    return f'<p><b>Returns</b> <code>{esc(result)}</code> {text}</p>'
