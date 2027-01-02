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


# Grouped defaults and omission behavior that the reference describes in prose.
DEFAULTS = {}
for line in (DATA / "defaults.txt").read_text().splitlines():
    term, description = line.split(" ", 1)
    if term in DEFAULTS:
        raise ValueError(f"Duplicate default description: {term}")
    DEFAULTS[term] = esc(description)


def parameters(row, forms):
    mod, name, _, _, *args = row
    if not args:
        return ""
    cells = []
    for arg in args:
        key, _, kind = arg.lstrip("?").partition(" : ")
        help_text = (PARAMETERS.get(f"{mod}.{name}.{key}")
                     or PARAMETERS.get(f"{mod}.{key}") or PARAMETERS.get(key))
        if not help_text:
            raise ValueError(f"Describe the parameter {mod}.{name}.{key}")
        optional = ""
        if arg.startswith("?"):
            values = {value for form in forms for value in re.findall(
                rf'\b{re.escape(key)}(?: : [\w.\[\]]+)? = ("[^"]*"|\w+\([^()]*\)|[^,) ]+)', form)}
            fallback = (DEFAULTS.get(f"{mod}.{name}.{key}")
                        or DEFAULTS.get(f"{mod}.{name}.*")
                        or DEFAULTS.get(f"{mod}.{key}"))
            if len(values) == 1 and values != {"omitted"}:
                value = values.pop()
                optional = f'Default <code>{esc(value)}</code>.'
            else:
                if not fallback:
                    raise ValueError(f"Describe the default or omission of {mod}.{name}.{key}")
                optional = fallback
        detail = f"{help_text} {optional}".rstrip()
        cells.append(f"<tr><td><code>{esc(key)}</code></td><td>{esc(kind or 'any')}</td><td>{detail}</td></tr>")
    return ('<strong class="paint">Parameters</strong><table><thead><tr><th>Name</th><th>Type</th>'
            '<th>Description</th></tr></thead><tbody>' + "".join(cells) + "</tbody></table>")


OWNED_RESOURCES = set("""
    animation animator archive camera canvas checked_binary file font http_request image
    net_host particle_emitter path_grid physics_body physics_joint physics_world preload_batch
    random_generator room_stream socket_handle sound spatial_index tile_collision tile_world
    tilemap timer tween websocket
""".split())

OPTIONAL_RESOURCES = {
    ("archive", "info"), ("fs", "info"), ("http", "poll"), ("locale", "font"),
    ("physics", "cast_capsule"), ("physics", "cast_circle"), ("physics", "cast_rect"),
    ("physics", "raycast"), ("resource", "take_preloaded"), ("steam", "cloud_read"),
    ("system", "battery"), ("tcp", "accept"), ("tcp", "receive"),
    ("tilemap", "background_image"), ("tilemap", "raycast"), ("udp", "receive"),
    ("ws", "receive"),
}


# The native registry uses any for several APIs whose returned values depend
# on the input. Describe their ownership contracts explicitly in the reference.
ANY_RESULTS = {
    ("binary", "decode"): "A restored scalar or owned collection. Free any returned collection when finished.",
    ("binary", "load"): "A restored scalar or owned collection. Free any returned collection when finished.",
    ("checked_binary", "field"): "An owned field descriptor dictionary, or nil in a gap. Free the dictionary when finished.",
    ("core", "get"): "The selected value, with managed entries borrowed from the collection. A supplied fallback is returned as-is.",
    ("core", "remove"): "The removed value, or nil if absent. Ownership of an owned entry transfers to the caller. Borrowed entries remain borrowed.",
    ("core", "copy"): "An independently owned copy. Free it when finished.",
    ("core", "create"): "An owned collection. Free it when finished.",
    ("json", "parse"): "A decoded scalar or owned collection. Free any returned collection when finished.",
    ("monitor", "modes"): "An owned array of mode dictionaries, or nil if the display is unavailable. Free the array when finished.",
    ("monitor", "info"): "An owned display dictionary, or nil if the display is unavailable. Free the dictionary when finished.",
    ("random", "choose"): "The selected array value, or nil if empty. Managed entries are borrowed.",
    ("random_generator", "choose"): "The selected array value, or nil if empty. Managed entries are borrowed.",
    ("steam", "result"): "The completed ticket value, or nil while pending. Free any returned owned dictionary or array.",
    ("resource", "info"): "An owned inspection dictionary, or nil if unavailable. Free the dictionary when finished.",
    ("tilemap", "instantiate"): "The result of the registered factory, or nil if no factory matches. Manage any returned owned resource in your game.",
}


def result_help(row):
    mod, name, kind, result, *_ = row
    if kind not in ("function", "static", "method"):
        return ""
    if result == "void":
        if (mod, name) == ("tween", "play"):
            return '<p><b>Awaited result</b> <code>tween.state</code> for this playback run.</p>'
        return ""
    text = ""
    if (mod, name) in ANY_RESULTS and result == "any":
        text = ANY_RESULTS[mod, name]
    elif mod == "grid" and result == "array":
        text = ("Free a new array when finished. If you pass <code>output</code>, the result "
                "borrows that array. Free the original only once.")
    elif mod == "tilemap" and name == "loaded_room":
        text = "A room belongs to the stream. If it is not loaded, you get <code>nil</code>."
    elif result == "signal":
        text = "The source owns this signal. Its lifetime follows the source."
    elif result == "voice":
        text = "Playback ends on completion or stop. The voice then expires."
    elif result == "tile_room":
        text = "The stream owns the room. Use it only while it is loaded."
    elif (mod, name) == ("scene", "list"):
        text = "Free the snapshot with <code>free()</code>. Its strings stay valid as scenes change."
    elif mod == "scene" and (result == "scene_instance" or name in {"current", "get"}):
        text = "The scene manager owns the instance. Use <code>scene.remove(instance)</code> to unload it."
    elif result == "scene_instance":
        text = "The scene manager owns the instance. Use <code>scene.remove()</code> to unload it."
    elif result == "net_peer":
        text = "The connection owns this handle. It expires on disconnect."
    elif result == "any" and (mod, name) in OPTIONAL_RESOURCES:
        text = "If the result is not <code>nil</code>, call <code>free()</code> when finished."
    elif result in OWNED_RESOURCES:
        text = "Call <code>free()</code> on this resource when you finish using it."
    elif result in ("array", "dict"):
        text = "Release the returned collection with <code>free()</code> when you finish using it."
    return f'<p><b>Returns</b> <code>{esc(result)}</code> {text}</p>'
