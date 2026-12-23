"""BlitUI product page and its dedicated documentation."""

import re

from lxml import html

from ui import DATA, DOC, LIB, SDK_NAME, VERSION, button, code, esc, icon, link, md, page, slug, turn_link

LANDING = "/tools/blitui/"
GUIDES = LANDING + "docs/"
IMAGES = {
    "animatedimage": ("Animation Editor showing a grid of sprite frames, a horizontal frame strip, timing controls and playback preview.", 1280, 800),
    "label-shadow": ("A Label child selected beneath an AnimatedImage, with the Text Shadow section expanded in the Inspector.", 1280, 800),
    "designer": ("Lantern Reach's inventory open in BlitUI, with a linked slot selected in the hierarchy and its public properties in the inspector.", 1660, 924),
    "layout": ("Root inventory container selected in the Designer with its layout properties and populated grid.", 1660, 924),
    "component": ("A reusable inventory slot open as its own blueprint.", 1660, 924),
    "properties": ("The Blueprint Properties editor showing the slot's public contract.", 1660, 924),
    "binding": ("The binding picker listing nested fields of an inventory item.", 1660, 924),
    "enum": ("The atlas region editor selecting one of the shared enum's item images.", 1080, 650),
    "array": ("The inventory's array of item dictionaries expanded in the property editor.", 760, 580),
    "drag": ("A highlighted insertion gap while an item record is being dragged to a new position.", 760, 580),
    "signals": ("The slot's public item_selected signal forwarding choose.pressed and its item argument.", 1660, 924),
    "overrides": ("A settings component instance with its public values in the inspector.", 986, 664),
    "theme": ("Editing the shared palette in the Lantern Reach theme.", 1184, 656),
    "patch": ("Nine-patch borders in the texture region editor.", 1080, 652),
    "font": ("Texture Font Editor detecting the glyphs of a pixel font.", 806, 628),
    "enum-values": ("The shared ItemKind enum editor with its named members and their associated image thumbnails.", 1660, 924),
    "completion": ("BlitLS completing the eight authored ItemKind enum members in VS Code.", 1258, 567),
    "hover": ("BlitLS hover showing a public button_label property's string type and description.", 1258, 371),
    "diagnostic": ("BlitLS warning BL3102 below an unknown authored enum member in VS Code.", 1258, 371),
    "menu": ("Lantern Reach main menu over a moonlit coast.", 960, 640),
    "hud": ("Lantern Reach HUD displaying vitality and aether meters.", 960, 640),
    "pack": ("Field pack with forty independently configured inventory slots.", 960, 640),
    "gear": ("Equipment screen showing the player's loadout.", 960, 640),
    "shop": ("Harbor shop with an item list and a selected item preview.", 960, 640),
    "craft": ("Crafting screen with a recipe list and a selected recipe.", 960, 640),
    "settings": ("Settings with volume sliders, checkboxes and a display quality choice.", 960, 640),
    "pack-tooltip": ("Inventory with a reusable item tooltip displayed above the slots.", 960, 640),
}


def guide_url(title):
    return GUIDES if title == "Designer overview" else GUIDES + slug(title) + "/"


def image_tag(key, eager=False):
    alt, width, height = IMAGES[key]
    loading = ' fetchpriority="high"' if eager else ' loading="lazy"'
    return (f'<img src="/assets/blitui/{key}.webp" alt="{esc(alt)}" '
            f'width="{width}" height="{height}"{loading}>')


def figure(key, caption, eager=False):
    return (f'<figure class="blitui-capture"><a href="/assets/blitui/{key}.webp">'
            f'{image_tag(key, eager)}</a><figcaption>{esc(caption)}</figcaption></figure>')


SHOWCASE = (
    ("menu", "Main menu", "Lantern Reach"),
    ("hud", "Game HUD", "Game HUD"),
    ("pack", "Inventory", "Inventory and equipment"),
    ("gear", "Equipment", "Inventory and equipment"),
    ("shop", "Shop", "Shop and crafting"),
    ("craft", "Crafting", "Shop and crafting"),
    ("settings", "Settings", "Settings menu"),
    ("pack-tooltip", "Item tooltips", "Inventory and equipment"),
)


def gallery():
    return '<div class="blitui-showcase">' + "".join(
        link(guide_url(topic), image_tag(key) + f"<span>{esc(title)}</span>")
        for key, title, topic in SHOWCASE
    ) + "</div>"


def actions():
    return ('<div class="blitui-actions">'
            + button(GUIDES, "Learn BlitUI")
            + button(LANDING + "#built-with-blitui", "View examples", secondary=True)
            + "</div>")


def landing():
    sections = [
        ("Visual interface design", "layout", "Containers and alignment",
         "Drag controls into the hierarchy, edit their properties and adjust the layout in the canvas. "
         "Arrange menus and HUDs with containers, alignment, stretching and layout guides.",
         "The inventory root with its hierarchy and layout controls."),
        ("Reusable components", "component", "Creating components",
         "Build a slot, meter or item card once. Link it into other blueprints, configure each instance "
         "independently and let source changes flow through to the instances.",
         "An inventory slot edited in its own blueprint."),
        ("Data-driven interfaces", "properties", "Public properties",
         "Expose the data your interface needs, from numbers and colors to enums, dictionaries and arrays. "
         "Choose shared definitions and associated image slices in the Designer.",
         "Public properties for the reusable inventory slot."),
        ("Visual data binding", "binding", "Visual data binding",
         "Connect a label, image or child component to authored data. Bind nested fields or array elements "
         "and update the whole interface by changing its public properties from Blit.",
         "Selecting a nested inventory field in the binding picker."),
        ("Themes and customization", "theme", "Themes and control states",
         "Give a game its own look with shared themes, nine-patch artwork, exact palette colors and "
         "control-specific states. Override a style where a single control needs a different treatment.",
         "Editing shared theme palette and appearance rules."),
        ("Pixel-perfect typography", "font", "Texture Font Editor",
         "Import texture fonts by detecting connected glyphs, adjust character and line spacing, "
         "and use native pixel dimensions or explicit scaling. Scalable fonts work alongside them.",
         "The Texture Font Editor with detected glyphs."),
        ("Native Blit integration", "completion", "Property member access",
         "Access named controls through .nodes, assign public data through .properties, and read authored "
         "enum members through .enums. Connect typed public signals directly to game logic.",
         "BlitLS completes authored enum member names in the editor."),
    ]
    body = ('<div class="blitui-landing">'
            '<div class="crumb">' + link("/", "Blit") + " › " + link("/tools/", "Tools") + ' › BlitUI</div>'
            '<section class="blitui-intro"><h1>Design. Compose. Reuse.</h1>'
            '<p class="lead">Build beautiful, data-driven game interfaces with BlitUI, the integrated visual '
            'interface designer for Blit.</p>'
            + ('<p class="hint">Available in the Development SDK.</p>' if VERSION == "next" else "")
            + figure("designer", "Lantern Reach inventory, reusable slots and the linked component inspector.", True)
            + actions() + "</section>")
    for title, key, topic, description, caption in sections:
        example = ""
        if key == "completion":
            example = code(
                'import ui\n'
                'pack := ui.load("assets/ui/inventory.ui")\n'
                'slot := pack.nodes.slot_01\n'
                'slot.properties.button_label = "Selected"\n'
                'print(slot.enums.ItemKind.Shell)\n'
                'free(pack)',
                "Lantern Reach inventory",
            )
        body += (f'<section class="blitui-feature" id="{slug(title)}"><div>'
                 f'<h2>{esc(title)}</h2><p>{esc(description)}</p>' + example
                 + link(guide_url(topic), "Read the guide " + icon("arrow-right"), "blitui-guide-link")
                 + "</div>" + figure(key, caption) + "</section>")
    body += ('<section class="blitui-built" id="built-with-blitui">'
             '<h2>Built with BlitUI</h2><p>Lantern Reach brings reusable components, themed controls, '
             'responsive layouts and ordinary Blit game logic together in one interface.</p>'
             + gallery()
             + link(guide_url("Lantern Reach"), "Explore Lantern Reach " + icon("arrow-right"), "blitui-guide-link")
             + '</section><section class="blitui-start"><h2>Start building with BlitUI</h2>'
             '<p>Explore the Designer workflow, practical guides and Standard Library reference.</p>'
             '<div class="blitui-actions">' + button(GUIDES, "Getting started")
             + button(LIB + "ui/", "UI reference", secondary=True)
             + "</div></section></div>")
    page(LANDING, "BlitUI visual interface designer",
         f"Design, compose and reuse game interfaces with BlitUI, the visual Designer in the {SDK_NAME}.",
         body, LANDING, "toolbox", "tools blitui")


GUIDE_IMAGES = {
    "AnimatedImage": [("animatedimage", "Select the source grid, arrange frames and preview the animation.")],
    "Parenting and shadows": [("label-shadow", "The Label Inspector with its Text Shadow properties and a live canvas.")],
    "Designer overview": [("designer", "The hierarchy, design canvas and properties inspector.")],
    "Your first interface": [("layout", "An authored panel with its layout properties.")],
    "Containers and alignment": [("layout", "Inspect the inventory layout in the Designer.")],
    "Creating components": [("component", "A single reusable slot."), ("designer", "Linked instances share the source layout.")],
    "Public properties": [("properties", "Define properties on the source component."), ("overrides", "Configure individual instances in the inspector.")],
    "Enums and image slices": [("enum-values", "The shared ItemKind enum and its image previews."), ("enum", "Select the image region associated with a member.")],
    "Dictionaries and arrays": [("array", "Expand a dictionary record in the array editor."), ("drag", "An insertion gap shows where a dragged item will be placed.")],
    "Shared definitions (.blitdefs)": [("enum-values", "Shared ItemKind members and image previews."), ("enum", "Shared enum members can reference atlas regions.")],
    "Visual data binding": [("binding", "Pick a nested field or array index to bind.")],
    "Custom signals": [("signals", "Forward a named button event and bind its item argument.")],
    "Property member access": [("hover", "Public property type and description from BlitLS.")],
    "Enum member access": [("completion", "Completion of the saved enum members."), ("diagnostic", "BlitLS warns when a member name is unknown.")],
    "Themes and control states": [("theme", "A rule in the shared theme.")],
    "Nine-patches and image slices": [("patch", "Adjust the stretchable region of a nine-patch.")],
    "Texture Font Editor": [("font", "Detect and edit texture font glyphs.")],
    "Game HUD": [("hud", "Lantern Reach's vitality and aether HUD.")],
    "Inventory and equipment": [("pack", "The field pack."), ("gear", "The equipment screen."), ("pack-tooltip", "A reusable item tooltip.")],
    "Settings menu": [("settings", "The running preferences screen.")],
    "Shop and crafting": [("shop", "The harbor outfitter."), ("craft", "The lantern workshop.")],
}


def chapters():
    source = (DATA / "blitui.md").read_text()
    groups = []
    for group in re.split(r"^# ", source, flags=re.M)[1:]:
        title, content = group.split("\n", 1)
        items = []
        for chapter in re.split(r"^## ", content, flags=re.M)[1:]:
            name, text = chapter.split("\n", 1)
            items.append((name, text.strip()))
        groups.append((title, items))
    return groups


def sidebar(groups, current):
    content = (f'<a class="blitui-doc-title" href="{GUIDES}">{icon("book-open")} BlitUI Documentation</a>'
               '<a class="find blitui-find" data-search-prefix="' + GUIDES + '" href="/search/">'
               + icon("search") + "Search BlitUI documentation…</a>")
    for group, topics in groups:
        content += f'<details data-group="{GUIDES + slug(group)}" open><summary>{esc(group)}</summary>'
        for name, _ in topics:
            target = guide_url(name)
            selected = ' class="selected" aria-current="page"' if name == current else ""
            content += f'<a href="{target}"{selected}>{esc(name)}</a>'
        content += "</details>"
    content += link(LANDING, "BlitUI overview") + link(LIB + "ui/", "Standard Library UI reference")
    return f'<details class="contents"><summary>BlitUI Documentation</summary><nav aria-label="BlitUI chapters">{content}</nav></details>'


def documentation():
    groups = chapters()
    ordered = [name for _, items in groups for name, _ in items]
    for group, items in groups:
        for title, text in items:
            url = guide_url(title)
            description = text.split("\n\n", 1)[0].replace("\n", " ")
            # The section titles in the Markdown sit one level below the page title.
            content = md(re.sub(r"^###", "##", text, flags=re.M)
                         .replace("/docs/next/", DOC).replace("/stdlib/next/", LIB))
            if title in GUIDE_IMAGES:
                content += "".join(figure(key, caption) for key, caption in GUIDE_IMAGES[title])
            if title == "Lantern Reach":
                content += gallery()
            tree = html.fragment_fromstring(content, create_parent="article")
            jumps = []
            for heading in tree.xpath(".//h2|.//h3"):
                key = heading.get("id") or slug(heading.text_content())
                heading.set("id", key)
                jumps.append(link("#" + key, esc(heading.text_content())))
            toc = ('<details class="onpage"><summary>' + icon("list") + ' On This Page</summary>'
                   '<nav aria-label="On this page">' + "".join(jumps) + '</nav>'
                   '<aside class="related"><strong>Related</strong>' + link(LANDING, "BlitUI overview")
                   + link(LIB + "ui/", "UI standard library") + link(DOC + "interfaces/retained-ui/", "Retained UI guide")
                   + "</aside></details>")
            idx = ordered.index(title)
            prev = turn_link(guide_url(ordered[idx - 1]), ordered[idx - 1], previous=True) if idx else ""
            following = turn_link(guide_url(ordered[idx + 1]), ordered[idx + 1]) if idx + 1 < len(ordered) else ""
            body = ('<div class="manual">' + sidebar(groups, title) + toc
                    + '<div class="chapter"><div class="crumb">' + link("/", "Blit") + " › "
                    + link(LANDING, "BlitUI") + " › " + esc(group) + "</div>"
                    + f'<h1 class="chapter-title">{esc(title)}</h1><p class="hint">BlitUI · {SDK_NAME}</p>'
                    + html.tostring(tree, encoding="unicode")
                    + f'<nav class="turn" aria-label="Previous and next guide">{prev}{following}</nav></div></div>')
            page(url, title + " · BlitUI Documentation", " ".join(description.split())[:180],
                 body, LANDING, "toolbox", "reference blitui-docs")


def pages():
    landing()
    documentation()
