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


HELP = {
    "color": "Color to use for drawing.",
    "bounds": "Position and size of the rectangle.",
    "center": "Point at the middle of the shape.",
    "radius": "Distance from the center to the edge.",
    "filled": "Use false to draw just the outline.",
    "thickness": "Width of the outline in logical pixels.",
    "linear": "Blend neighboring pixels when sampling the texture.",
    "region": "Part of the source to draw. Omit it to use the whole image.",
    "tint": "Multiply each color channel by this color.",
    "opacity": "How much of the source shows through.",
    "node": "The control you want to work with.",
    "parent": "The container that holds the child.",
    "children": "Controls to place inside this container.",
    "padding": "Space inside the edges of the container.",
    "spacing": "Space between adjacent items.",
    "map": "The tilemap to use.",
    "layer": "A layer name or zero-based index.",
    "bus": "Name of the mixer bus.",
    "voice": "The playback handle returned by audio.play.",
    "sound": "A sound loaded into memory or opened for streaming.",
    "pitch": "Playback speed and pitch. Use 1 for the original sound.",
    "pan": "Stereo balance from −1 (left) to 1 (right).",
    "loop": "Play again when playback reaches the end.",
    "font": "Font to use for this text.",
    "wrap": "Width in logical pixels before text wraps.",
    "line_spacing": "Extra space between lines.",
    "outline_color": "Color of the outline around the letters.",
    "shadow_color": "Color of the text shadow.",
    "unscaled": "Use real elapsed time even when the game clock is paused.",
    "endian": "Order of bytes in a field that spans several bytes.",
    "bytes": "Packed byte array containing the data.",
    "minimum": "Lower limit.",
    "maximum": "Upper limit.",
    "seed": "Starting value for a repeatable sequence.",
    "collection": "The collection to inspect or change.",
    "identifier": "Entity name as written in the map editor.",
    "factory": "Function that creates a game object from an imported entity.",
    "registry": "Dictionary that associates entity names with factory functions.",
    "angle": "Angle of rotation.",
    "camera": "The camera that defines the view.",
    "tile": "Tile ID from the tileset.",
    "position": "Coordinates of the point.",
    "emitter": "The particle emitter to use.",
    "delta": "Time since the previous update, in seconds.",
    "file": "An open file handle.",
    "path": "Path to the file or folder.",
    "image": "The image to read or change.",
    "width": "Horizontal size.",
    "height": "Vertical size.",
    "x": "Horizontal coordinate.",
    "y": "Vertical coordinate.",
    "seconds": "Duration in seconds.",
    "input": "Data to process.",
    "canvas": "Offscreen surface to use.",
}
SPECIFIC = {
    "draw.clear.color": "Fill the whole drawing surface with this color.",
    "draw.line.width": "Line width in logical pixels.",
    "draw.line.start": "First endpoint of the line.",
    "draw.line.finish": "Last endpoint of the line.",
    "draw.blit.source": "Image, canvas or animation instance to draw.",
    "draw.blit.position": "Where to place the pivot on the drawing surface.",
    "draw.blit.origin": "Pivot in pixels relative to the selected region.",
    "draw.blit.rotation": "Clockwise angle in degrees.",
    "draw.blit.scale": "Horizontal and vertical scale. A negative value mirrors that axis.",
    "draw.target.target": "Canvas to draw on, or nil to draw on the window.",
    "draw.camera.camera": "Camera to apply, or nil for screen coordinates.",
    "draw.text.text": "A string or a sequence of colored text runs.",
    "draw.text.position": "Upper left corner of the text.",
    "draw.text.visible": "Number of characters to reveal. Omit to show the whole string.",
    "draw.text.size": "Font height in logical pixels. Zero uses the default size.",
    "draw.text.spacing": "Extra space between characters.",
    "draw.text.direction": "Reading direction for the paragraph.",
    "draw.text.align": "Horizontal alignment inside the wrapping width.",
    "draw.text.sdf": "Use distance fields for scalable glyphs.",
    "draw.text.outline": "Width of the text outline.",
    "draw.text.shadow": "Offset of the text shadow.",
    "blit.mode7.height": "Camera height in source pixels.",
    "blit.mode7.focal": "Focal length in destination pixels. Zero uses half the destination height.",
    "blit.mode7.horizon": "Horizon as a fraction of the destination height.",
    "blit.mode7.origin": "Camera position in source pixels.",
    "tilemap.register_entity.arguments": "Extra arguments to pass after the entity, in array order.",
    "audio.play.loop_end": "Time in seconds at which the loop starts over. The end is exclusive.",
    "audio.play.loop_start": "Time in seconds to return to on each loop.",
    "audio.play.volume": "Gain from 0 to 16. Use 1 for the original volume.",
}


def parameters(row, forms):
    mod, name, _, _, *args = row
    if not args:
        return ""
    cells = []
    for arg in args:
        key, _, kind = arg.lstrip("?").partition(" : ")
        help_text = SPECIFIC.get(f"{mod}.{name}.{key}") or HELP.get(key)
        if key == "offset" and mod in ("binary", "checked_binary"):
            help_text = "Zero-based byte position where the field starts."
        if key == "amount" and mod == "easing":
            help_text = "Progress from 0 at the start to 1 at the end."
        if mod == "draw" and key in ("a", "b", "c"):
            help_text = "One corner of the triangle."
        if key == "...":
            help_text = "Pass any number of values in order."
        optional = ""
        if arg.startswith("?"):
            values = {value for form in forms for value in re.findall(
                rf'\b{re.escape(key)} = ("[^"]*"|\w+\([^()]*\)|[^,) ]+)', form)}
            if len(values) == 1:
                optional = f'Default <code>{esc(values.pop())}</code>.'
            else:
                optional = "Optional."
        detail = " ".join(filter(None, (help_text, optional))) or "Required."
        cells.append(f"<tr><td><code>{esc(key)}</code></td><td>{esc(kind or 'any')}</td><td>{detail}</td></tr>")
    return ('<strong class="paint">Parameters</strong><table><thead><tr><th>Name</th><th>Type</th>'
            '<th>Description</th></tr></thead><tbody>' + "".join(cells) + "</tbody></table>")


def result_help(row):
    mod, name, kind, result, *_ = row
    if kind not in ("function", "static", "method"):
        return ""
    if result == "void":
        return ""
    text = ""
    if result == "signal":
        text = "Borrow this signal while its source is alive. Do not free it separately."
    elif result == "voice":
        text = "Playback ends on completion or stop. The voice then expires."
    elif result == "tile_room":
        text = "The stream owns the room. Use it only while it is loaded."
    elif result == "ui_node":
        text = "Free an independent node when finished. Once attached, its parent owns it."
    elif result in ("image", "canvas", "sound", "font", "timer", "camera", "checked_binary",
                    "tilemap", "tile_world", "room_stream", "physics_world", "path_grid", "random_generator"):
        text = "Call <code>free()</code> on this resource when you finish using it."
    elif result in ("array", "dict"):
        text = "Release the returned collection with <code>free()</code> when you finish using it."
    return f'<p><b>Returns</b> <code>{esc(result)}</code> {text}</p>'
