## Fonts and text

### Measure a label

Compare two sizes before reserving space on a button. This works without opening a window.

```blit
import font

print(font.measure("Play", size = 16))
print(font.measure("Play", size = 32))
```

### Check character coverage

Test the embedded font before adding a fallback. A handle from `font.default()` belongs to you.

```blit
import font

face := font.default()
print(font.has_glyph(face, "A"))
print(font.has_glyph(face, "ß"))
free(face)
```

### Center a title

Measure and draw with the same size. Subtract half the measured width from the screen center.

```blit
import window
import draw
import font

window.create(320, 180, "Title")
size := font.measure("Ready", size = 28)

fn draw()
    draw.clear(#101113)
    x := 160 - size.x / 2
    draw.text("Ready", vec2(x, 60), #ffe9c8, size = 28)
end
```

## Retained UI

### Give the HUD its own resolution

Open the window with the gameplay resolution, then choose a separate
resolution for window UI.

```blit
import ui
import window

window.create(1280, 720, "Survey", 160, 90, scale = window.scale.PIXEL_PERFECT)
ui.set_viewport(640, 360, scale = window.scale.PIXEL_PERFECT, filter = window.filter.NEAREST)
```

Call `ui.update` and `ui.draw` on your HUD as usual. Blit maps pointer input
into the UI viewport and composites the HUD over gameplay. If the window
crops the UI, menus, tooltips and floating windows fit within the visible
area. A HUD can receive input over the gameplay letterbox. Gameplay input
still uses the gameplay resolution. Call `ui.reset_viewport()` to return
the HUD to the gameplay viewport.

### Build a menu

A container owns its attached controls. Free the root once after inspecting its children.

```blit
import ui

menu := ui.vbox()
ui.add(menu, ui.label("Paused"))
ui.add(menu, ui.button("Continue"))
print(ui.child_count(menu))
free(menu)
```

### Parent controls freely

A Label may own an Image or another Label. The child uses the selected
parent's available rectangle and can be positioned using offsets. A container
child continues using its own layout for its descendants.

```blit
import ui

parent := ui.label("Mission", size = 18)
ui.style(parent, size = vec2(120, 48))
child := ui.label("Ready", size = 12)
ui.style(child, offset = vec2(8, 24))
ui.add(parent, child)
ui.layout(parent)
assert(ui.parent(child) == parent)
free(parent)
```

### Layer overlapping controls

Layers are signed and default to zero. Higher layers appear above lower layers,
and equal layers follow sibling order. A child with a negative layer appears
behind an ordinary parent control. Picking and pointer input follow the visual
order. Container backdrops sit below their children.

```blit
import ui

back := ui.panel(size = vec2(50, 30))
front := ui.panel(size = vec2(50, 30))
ui.style(back, layer = -1)
root := ui.panel([front, back], size = vec2(50, 30))
ui.layout(root)
assert(ui.pick(root, vec2(5, 5)) == front)
ui.style(back, layer = 1)
assert(ui.pick(root, vec2(5, 5)) == back)
free(root)

parent := ui.label("Parent")
ui.style(parent, size = vec2(50, 30))
child := ui.label("Child")
ui.style(child, size = vec2(50, 30), layer = -1)
ui.add(parent, child)
ui.layout(parent)
assert(ui.pick(parent, vec2(5, 5)) == parent)
ui.style(child, layer = 0)
assert(ui.pick(parent, vec2(5, 5)) == child)
free(parent)
```

### Give a Label a text shadow

A shadow uses the existing font and does not change the Label's natural size.
Signed offsets are in logical pixels and default to `vec2(1, 1)`.
The default transparent color disables its paint pass.

```blit
import ui

caption := ui.label("Moonrise", size = 24)
before := ui.layout(caption)
ui.style(caption, shadow_color = #000000a0)
assert(ui.layout(caption) == before)
free(caption)
```

### Build an AnimatedImage in code

Share one editable definition between two controls. Each control owns its
player, so adjusting one frame or speed leaves the other independent.

```blit
import animation
import image
import ui

sheet := image.create(32, 16, #9ed9b7)
regions := animation.grid_regions(image.size(sheet), vec2(16, 16))
clips := animation.sequence()
animation.set_clip(clips, "default", regions, fps = 8, source = sheet)
free(regions)
free(sheet)
a := ui.animatedimage(clips, autoplay = false)
b := ui.animatedimage(clips, autoplay = false)
free(clips)
animation.set_frame(a.animator, 1)
assert(animation.frame(b.animator) == 0)
free(ui.hbox([a, b]))
```

### Inspect a control

Read the runtime registry when building an inspector or a control picker.
The child check works with control kinds before you create a node.

```blit
import ui

info := ui.control_info(ui.control.MENUITEM)
assert(info.constructor == "menuitem")
assert(ui.control_accepts(ui.control.MENUITEM, ui.control.POPUPMENU))
assert(ui.control_accepts(ui.control.MENUITEM, ui.control.LABEL))
free(info)
```

### Check a blueprint asset

Run `blitui check assets/ui/hud.ui` from the project root to validate a saved blueprint without opening the editor. Windows accepts `assets\ui\hud.ui` as well. BlitUI reports the dependency chain when a file is missing or part of a cycle. The Designer can preserve a draft with unresolved resources and report a warning. The strict check still fails until the resources are repaired. Publishing includes required media from the saved blueprint's resource table.

### Instantiate a blueprint

Prepare a definition once to create several independent copies. Name the
label `status` in the BlitUI hierarchy and save it with the panel. Its named
entry returns the retained label, with the same functions and signals as a
label created in Blit.

```blit
import ui

fn status_panel(definition : ui_blueprint, message : string) -> ui_node
    panel := ui.instantiate(definition)
    ui.set_text(panel.nodes.status, message)
    return panel
end
```

### Change a named control

Build a small HUD with a named label and button. The root owns both controls.
Use the root’s `find` method to borrow a programmatically named control.
Change its label, subscribe to the button, and activate it. A saved blueprint
also provides a scoped `nodes` view. Free the root when the HUD is removed.

```blit
import ui

hud := ui.vbox()
ui.add(hud, ui.label("Score 0", name = "caption"))
ui.add(hud, ui.button("Collect", name = "collect"))

fn collect_coin()
    hud.find("caption").set_text("Score 1")
end

hud.find("collect").pressed.connect(collect_coin)
hud.find("collect").activate()
assert(hud.find("caption").text == "Score 1")
free(hud)
```

### Navigate named nodes

When the language server resolves a local blueprint, completion lists the
hierarchy names in the current instance scope and suggests properties, methods
and signals for each control. For a linked component,
follow its instance name before using the component's own `nodes` view. In the
supplied VS Code and Neovim integrations, Go to Definition opens the
saved blueprint's read-only reference listing at the selected name.
If code can replace the blueprint at runtime, reference lookup uses the
loaded file. A save under an explicit workspace directory affects the
references for that asset and leaves equally named assets in other
directories available for completion and navigation.

### Run the Tidelight Survey HUD

From the source tree's `examples/tidelight` directory, run
`blit main.bl`. Collect three samples and walk to the relay. The HUD
updates player status and quest progress, announces new sectors and
pickups, and shows the current position in a live minimap.

Press I to open the supply depot and drag supplies into the eight-slot
field pack. You can scroll through 10,000 items and reorder supplies
within either collection. The depot GridView and pack ListView share a
blueprint row template with the drag preview.

Open `blitui assets/ui/hud.ui` in the same directory to inspect the
blueprint, its shared theme, and its two linked copies of the quest
component. Each copy has its own exposed title and progress. The game
prepares a separate item definition once and instantiates it for each
pickup. Its map is a canvas drawn by the game and displayed by the
blueprint's CanvasView.

### Preview an editable blueprint

Build a preview with the same retained controls used by the saved game.
Pass the intended filename so the preview checks the same component
dependencies as a save.

```blit
import ui

draft := {control := ui.control.LABEL, properties := {text := "Ready"}}
preview := ui.preview_blueprint("status.ui", draft)
print(ui.text(preview))
free(preview)
free(draft)
```

### Discover a UI workspace

Run `blitui` from a project terminal to discover `blit.project` automatically. You can also open a project directory, an explicit manifest or an individual `.ui` asset.
Use the catalog to find local blueprints, reusable components, images, fonts
and theme files. The catalog reports missing assets alongside the results.

```blit
import ui

fn list_workspace(path : string)
    project := ui.open_project(path)
    catalog := ui.project_assets(project)
    for asset in catalog.assets then
        print(asset.path)
    end
    for issue in catalog.issues then
        print(issue.path, issue.message)
    end
    free(catalog)
    free(project)
end
```

After external changes to linked components, rebuild the workspace and list
the blueprints whose compiled bytes changed.

```blit
import ui

project := ui.open_project()
changes := ui.rebuild_project(project, revisions = true)
for change in changes then
    print(change.path, change.before, change.after)
end
free(changes)
free(project)
```

### Edit a blueprint with blitui

With the SDK's `bin` directory on PATH, run `blitui` to choose a project folder
or pass a project, manifest or blueprint path on the command line. Use the
Blueprints browser to open several documents and the Hierarchy to select a
control. Choose an exposed property in the inspector, edit its value, and
apply the change. File →
Save blueprint rebuilds saved blueprints that depend on the changed file.
Choose **File → Rebuild linked blueprints** after changing components outside
the editor or to retry an interrupted rebuild. **View → Refresh project
assets** rescans the workspace. Both commands reload externally changed
clean blueprint tabs and preserve unsaved drafts. The asset browsers keep
selected files by path and clear the selection when a file disappears.

Select several nodes in the Hierarchy to copy, duplicate or remove them
together. **Paste as children** adds the copied nodes to the inspected
container in hierarchy order. A parent and its selected descendants are
copied as one subtree. Paste and duplicate each create one undo step.

Select a control under an inactive tab or collapsed fold in the Hierarchy to
reveal it in the design viewport. The authored page and fold states apply
when you run the interactive preview.
Select an attached tooltip or a nested window to preview its design. Click
the sampled content on the canvas to select that control in the Hierarchy.

Run preview or press F6 to interact with the actual retained controls at the
selected preview resolution. Press Escape to return to the editor when the
preview has no open popup to dismiss.

## Retained UI / UI visuals and values

### Center a pixel-art button texture

Image and TextureButton use `ui.image_mode` to stretch, center, fit, cover,
or tile a texture. `CENTER` keeps a 12×12 atlas slice at 12×12 logical
pixels inside a 16×16 button. The whole button remains clickable in every
state. Choose `image_mode` in BlitUI's inspector for a saved blueprint.
This example uses the atlas from `examples/tidelight`.

```blit
import image
import ui

atlas := image.load("assets/art/plates.png")
plate := image.slice(atlas, 0, 0, 12, 12)
button := ui.texturebutton(plate, mode = ui.image_mode.CENTER)
ui.style(button, size = vec2(16, 16))
free(plate)
free(atlas)
free(button)
```

### Preview and save a theme

Apply the same theme document to a retained preview or save it for a game.
A blueprint can refer to the saved asset through its `theme` property.

```blit
import font
import ui

style := {rules := [{
    control := ui.control.BUTTON,
    style := {padding := vec2(12, 8), font_size := 18, text_align := font.align.CENTER},
    parts := [
        {part := ui.part.BACKGROUND, color := #304561},
        {part := ui.part.BACKGROUND, state := ui.state.HOVERED, color := #456481}
    ]
}]}
preview := ui.preview_theme(style)
button := ui.button("Continue")
ui.set_theme(button, preview)
ui.save_theme("station.uitheme", style)
free(preview)
free(button)
free(style)
```

### Preview a theme with a missing image

When repairing moved media, pass the previous theme document as `repair_from`
to `ui.preview_theme`. If a resource from the previous document is still
missing, the preview skips its image paint or uses the inherited font.
New paths must resolve, and every available image and font is
validated normally. The designer shows the remaining missing path as you
repair references. Saving a theme requires every reference to resolve.

```blit
import ui

previous := {rules := [{control := ui.control.PANEL,
    parts := [{part := ui.part.BACKGROUND, image := "assets/old-plate.png"}]}]}
draft := copy(previous, deep = true)
draft.rules[0].style = {minimum := vec2(96, 48)}
theme := ui.preview_theme(draft, repair_from = previous)
panel := ui.panel()
ui.set_theme(panel, theme)
ui.layout(panel)
assert(ui.bounds(panel).width == 96)
free(panel)
free(theme)
free(draft)
free(previous)
```

### Update a slider

Read the value back after changing the volume from 20 to 75.

```blit
import ui

volume := ui.slider(0, 100, value = 20)
ui.set_value(volume, 75)
print(ui.value(volume))
free(volume)
```

### Display a score

Create the label once. Change its text as the score increases.

```blit
import window
import draw
import ui

window.create(320, 180, "Score")
label := ui.label("Score 0")
ui.set_text(label, "Score 25")

fn draw()
    draw.clear(#101113)
    ui.draw(label, vec2(12, 12))
end

fn exit()
    free(label)
end
```

### Wrap a row when the viewport narrows

Give the flow an available width. With room for two items, the third starts a second row and increases the height of the enclosing stack.

```blit
import ui

items := ui.hflow([ui.panel(size = vec2(12, 8)), ui.panel(size = vec2(12, 8)),
    ui.panel(size = vec2(12, 8))], spacing = 2)
ui.style(items, horizontal = ui.align.STRETCH)
root := ui.stackpanel(items, axis = ui.axis.VERTICAL)
assert(ui.layout(root, size = vec2(30, -1)).height == 18)
assert(ui.layout(root, size = vec2(40, -1)).height == 8)
free(root)
```

### Switch between retained tab pages

Give the child panels names for their tab captions. The selected page supplies
the body layout, so the panel can grow when a larger page becomes active.

```blit
import ui

overview := ui.panel(name = "Overview", size = vec2(80, 30))
details := ui.panel(name = "Details", size = vec2(80, 54))
tabs := ui.tabpanel([overview, details])
initial := ui.layout(tabs)
ui.set_value(tabs, 1)
assert(ui.value(tabs) == 1)
assert(ui.layout(tabs).height == initial.height + 24)
free(tabs)
```

### Group toggle buttons

Give sibling controls the same group name to let them share one selection.
The group can mix buttons and toggle switches.

```blit
import ui

day := ui.button("Day")
night := ui.toggleswitch("Night")
root := ui.hbox([day, night], spacing = 8)
ui.toggle(day, group = "appearance")
ui.toggle(night, group = "appearance")
ui.set_value(day, true)
ui.set_value(night, true)
assert(ui.value(night) == true)
assert(ui.value(day) == false)
free(root)
```

### Choose a caption from a dropdown

Set `dropdown = true` to open a list. Use the selected index to read the
current choice and connect `changed` to respond to user selection.

```blit
import ui

palette := ui.optionbutton(["Slate", "Fern", "Amber"], selected = 1, dropdown = true)
assert(ui.text(palette) == "Fern")
ui.set_value(palette, 2)
assert(ui.text(palette) == "Amber")
ui.skin_part(palette, ui.part.POPUP, #273a50)
ui.skin_part(palette, ui.part.POPUP, #355275, state = ui.state.HOVERED)
free(palette)
```

The popup surface and its choice rows have separate paints. Use `ITEM` for
an individual row's normal, focused, selected, hovered, or pressed paint.

### Bind a color picker to a preview

Use the `color` from `changed` to repaint a preview. A ColorPickerButton
opens the same RGBA editor in a popup. A channel's hover paint requires the
pointer to be over the visible row. A captured channel keeps its pressed
paint while you drag away from the row.

```blit
import ui

brush := ui.colorpickerbutton("Brush", value = #407abd)
sample := ui.panel(size = vec2(88, 32))
controls := ui.hbox([brush, sample], spacing = 8)

fn paint_sample(value : color)
    ui.paint(sample, background = value)
end

paint_sample(ui.value(brush))
brush.changed.connect(paint_sample)
ui.set_value(brush, #ffc366)
assert(ui.value(brush) == #ffc366)
ui.colorpicker_modes(brush)
ui.colorpicker_mode("hsv")
assert(ui.value(brush) == #ffc366)
free(controls)
```

Enable editing modes to choose RGBA 255, RGBA 1.0, HSV and HSL. Enabled
pickers share the application's selected mode. The unmodified color value and
`changed` signal continue to use RGBA bytes. A mode change emits no color
signal; an enhanced standalone picker has room for its tabs and fields at
`vec2(360, 220)`.

### Color parts of a Label

Use **text_runs** in the designer's property inspector. Add a run for each
part of the caption. Clear **Theme color** on a run to choose its color
with the swatch. Choose **Apply** to update the preview. Use **text** to
replace the whole caption with plain text.

Blit authoring code passes a native color in each colored run. The saved
Label uses the same layout and paint as a Label created in code.

```blit
import ui

draft := {control := ui.control.LABEL, properties := {
    text_runs := ["Battery ", {text := "12%", color := #ffb34c}]
}}
preview := ui.preview_blueprint("status.ui", draft)
assert(ui.text(preview) == "Battery 12%")
free(preview)
free(draft)
```


## Retained UI / Fixed-size collections

### Keep inventory selection when the display order changes

Each tile has a stable ID that the collection uses for selection. Replace
the displayed items to reorder them.

```blit
import ui

inventory := ui.gridview()
ui.set_items(inventory, [{id := 8, text := "Map"}, {id := 42, text := "Lantern"}])
ui.select_item(inventory, 42)
ui.set_items(inventory, [{id := 42, text := "Lantern"}, {id := 8, text := "Map"}])
chosen := ui.item_selection(inventory)
assert(count(chosen) == 1 and chosen[0] == 42)
free(chosen)
free(inventory)
```

### Customize a virtualized inventory tile

Create a reusable tile with a named label. The view fills that label and
calls the binder with the logical item ID when it assigns the tile.

```blit
import ui

fn make_tile() -> ui_node
    return ui.hbox([ui.panel(name = "marker", size = vec2(8, 16)),
        ui.label("", name = "caption")], spacing = 5)
end

fn bind_tile(tile : ui_node, id : int)
    ink := #9fb6d9
    if id == 42 then ink = #eab05d end
    ui.paint(ui.find(tile, "marker"), background = ink)
end

inventory := ui.gridview()
ui.set_items(inventory, [{id := 8, text := "Map"}, {id := 42, text := "Lantern"}])
ui.set_item_template(inventory, make_tile, bind = bind_tile)
ui.layout(inventory, size = vec2(200, 80))
free(inventory)
```

## Retained UI / UI authoring workspaces

### Preview a reusable theme in Blit UI Designer

Open a project with `blitui` and choose **File → New theme** to create a
`.uitheme` asset. Choose a control kind for the rule, then use the style,
palette, or paint controls to edit it. A named rule applies when the
matching control has that variation. The preview displays the chosen kind
with example content, including menus, tooltips, and windows. **Test
controls** lets you try the retained control's interactive states. The state
list follows the selected control and part. If an older asset has a paint
for an unused state, the editor labels it and preserves it when saving.
Press F6 to return to the theme editor.

Use **Region & patch…** on a paint with a texture to choose an atlas
region. Drag the patch guides to set the borders and use the preview to
inspect the selected mode and fill settings. Save the theme and assign it
to a blueprint node to apply it to the node and its descendants.

To draw a passive popup into a canvas from your own Blit tools, pass the
popup to `ui.draw` from a separate sample tree.

```blit
import canvas
import draw
import ui

sample := ui.dialog(ui.label("Example"), title = "Theme sample")
root := ui.panel(sample)
target := canvas.create(320, 180)
draw.target(target)
draw.clear(#101722)
ui.draw(root, preview_overlay = sample)
assert(not ui.popup_open(sample))
draw.target(nil)
free(target)
free(root)
```

### Inspect layout in the design viewport

Open a blueprint in `blitui` and select a control in the preview. Turn on
**Layout** to see its padding, margins, and anchor. Enable **Grid** to
snap resize dimensions and move positions to the chosen spacing. Drag the
center cross on an independently positioned control to change its offset
relative to its layout anchor. Children in flow, grid, split, and collection
layouts use their container's positioning and have no move grip. Press
**Escape** or switch window focus during a drag to restore the previous
layout. Drag with the middle mouse button or enable **Pan** to move the
viewport. Scroll to zoom and use **Fit** to center the preview again.

Authoring tools can also read the retained layout. This example picks a
passive label and reads its padded content bounds. Use `ui.visible_bounds`
when you only need the clipped rectangle.

```blit
import ui

caption := ui.label("Status")
ui.style(caption, padding = 4, size = vec2(100, 40))
ui.layout(caption)
assert(ui.pick(caption, vec2(20, 12)) == caption)
assert(ui.visible_bounds(caption) == ui.bounds(caption))
geometry := ui.layout_info(caption)
assert(geometry.content == rect(4, 4, 92, 32))
assert(geometry.offset == vec2(0, 0))
assert(not geometry.independent_position)
free(geometry)
free(caption)
```

### Reorder controls in the hierarchy

Drag a row above or below another row to reorder it. Drop over the center
of a compatible container row to move the control and its children into
that container. The hierarchy keeps selections and expanded branches with
their controls through a move, Undo, and Redo. Select several rows to
remove them with **Edit → Remove selected nodes**.

### Edit tooltip content and row templates

In `blitui`, select a control and choose **Edit → Add tooltip**. Expand
the attachment in the hierarchy to change its caption or add controls.
Use **Run preview** to test the hover delay and content.

On a ListView, GridView, or TreeView, choose **Edit → Add row template**.
The collection's shared row pool fills the template's `caption` label
from the logical item. Select the template in the hierarchy or click a
rendered row control in the design viewport. The editor shows a temporary
sample when the selected template belongs to an empty collection.
**Run preview** starts with the authored items. You can also drag images,
fonts, and themes from **Resources** onto compatible inspector properties.
A drop on a ninepatch property opens the texture region and patch editor.

To reuse a saved component, drag it from **Blueprints** into the
hierarchy. A drop inside a collection with an available template slot
sets its row template. A Tooltip blueprint dropped on a control becomes
its hover content. The designer reports the dependency chain if the
link would create a cycle.

### Recover a draft after closing the designer

The designer checkpoints applied blueprint and theme edits while you work.
On reopening the project, choose a draft in the recovery window, or open
the list from **File → Recover drafts…**. Restore the draft to review the
changes. If the original has since changed, give the draft a new path to
keep both. Save explicitly when you're ready to write the asset.

Authoring tools can also guard a save with a content revision. This example
creates a blueprint at an unused path, edits it, and saves the change only
if the original revision still matches.

```blit
import fs
import ui

draft := {control := ui.control.BUTTON, properties := {text := "Open"}}
revision := ui.save_blueprint("my-button.ui", draft, expected_revision = "")
assert(ui.asset_revision("my-button.ui") == revision)
draft.properties.text = "Continue"
ui.save_blueprint("my-button.ui", draft, expected_revision = revision)
fs.remove("my-button.ui")
free(draft)
```

### Organize resources in a tree

Supply stable IDs and parent relationships to a TreeView. A collapsed
branch preserves selection on its descendants. Use the connector part to
style the lines beside child rows.

```blit
import ui

resources := ui.treeview()
ui.skin_part(resources, ui.part.CONNECTOR, #769eab)
ui.set_items(resources, [
    {id := 1, text := "Assets", expanded := true},
    {id := 2, text := "Textures", parent := 1},
    {id := 3, text := "Sounds"}
])
ui.select_item(resources, 2)
ui.move_tree_item(resources, 3, 1, "inside")
ui.set_item_expanded(resources, 1, false)
chosen := ui.item_selection(resources)
assert(count(chosen) == 1 and chosen[0] == 2)
free(chosen)
free(resources)
```

## Retained UI / Reusable themes

### Give a progress bar a warning theme

The variation switches just this bar to a warning track and fill. Other bars sharing the theme still use their base rules.

```blit
import canvas
import draw
import image
import ui

theme := ui.theme_create()
ui.theme_skin_part(theme, ui.control.PROGRESSBAR, ui.part.TRACK, #402b20, variation = "warning")
ui.theme_skin_part(theme, ui.control.PROGRESSBAR, ui.part.FILL, #f5a342, variation = "warning")
meter := ui.progressbar(0, 1, value = 0.5)
ui.set_theme(meter, theme)
ui.set_variation(meter, "warning")
free(theme)

target := canvas.create(96, 16)
draw.target(target)
ui.draw(meter)
pixels := canvas.to_image(target)
assert(image.get_pixel(pixels, 10, 8) == #f5a342)
assert(image.get_pixel(pixels, 80, 8) == #402b20)
free(pixels)
free(target)
free(meter)
```

### Skin a color swatch

Both color pickers and color picker buttons paint the swatch in two layers.
`SWATCH` supplies its background, and `SWATCH_COLOR` supplies the color sample.
The sample paint is tinted by the control's current RGBA value. White areas
show the current color and transparent areas reveal the background. Use a white
image or ninepatch with transparent cutouts to define the sample's shape.

```blit
import ui

picker := ui.colorpickerbutton("Paint", value = #4779bb)
ui.skin_part(picker, ui.part.SWATCH, #212936)
ui.skin_part(picker, ui.part.SWATCH_COLOR, #ffffff)
ui.skin_part(picker, ui.part.SWATCH_COLOR, #00000000, state = ui.state.DISABLED)
free(picker)
```

### Skin a window frame

Set `FRAME` on a UIWindow, Dialog, or FileDialog to paint an outer border.
`POPUP` still paints the surface. A color draws a border one logical pixel wide inside
the window, and a frame ninepatch with its center omitted preserves the
view of the content. A focused frame follows focus into the window's controls.
Use `FOCUS` for a separate paint that appears while the overlay or a control
inside it has focus. Its `NORMAL` paint is the fallback for `FOCUSED`.
Use a patch with transparent areas to keep the frame and content visible.

```blit
import ui

tools := ui.window(ui.textbox("Search"), title = "Tools", size = vec2(220, 120))
ui.skin_part(tools, ui.part.POPUP, #192737)
ui.skin_part(tools, ui.part.FRAME, #4e627b)
ui.skin_part(tools, ui.part.FRAME, #83cdd8, state = ui.state.FOCUSED)
root := ui.panel(tools)
ui.open_popup(tools)
free(root)
```

### Skin a split divider

Use `DIVIDER` for the drag area and `HANDLE` for the centered grip. Give the
grip its own pointer and focus colors while keeping both panes in automatic
layout. Hover follows the visible divider as the pane layout changes.
Focus the divider with both panes visible, then use the arrow keys
or controller D-pad to move it. A split emits `.focused` and `.blurred` as
focus changes. Disabling the split releases an active pointer drag.

```blit
import ui

split := ui.hsplit([ui.label("Assets"), ui.label("Preview")], spacing = 8)
split.focused.connect(fn() print("Split divider focused") end)
ui.skin_part(split, ui.part.DIVIDER, #263747)
ui.skin_part(split, ui.part.HANDLE, #71859d)
ui.skin_part(split, ui.part.HANDLE, #7fbcfa, state = ui.state.PRESSED)
ui.focus(split)
free(split)
```

### Skin a menu separator

An image or ninepatch sets the thickness of a separator's `DIVIDER` from
its source. Give the separator enough room in its cross axis. It will
center the paint and use the row's width inside a popup menu. You can
still use `BACKGROUND` independently behind the divider.

```blit
import image
import ui

divider := ui.hseparator()
ui.style(divider, minimum = vec2(1, 7))
art := image.create(3, 5, #547391)
ui.skin_part(divider, ui.part.DIVIDER, art,
    patch = ninepatch(rect(0, 0, 3, 5), rect(1, 1, 1, 1)))
free(art)
menu := ui.popupmenu([ui.menuitem("Open"), divider, ui.menuitem("Close")])
free(menu)
```

### Add step buttons to a scrollbar

Enable arrows to supplement normal thumb dragging. Skin the decrement and
increment buttons independently.

```blit
import ui

position := ui.hscrollbar(0, 100, value = 30, increment = 5, page = 20, arrows = true)
ui.skin_part(position, ui.part.DECREMENT, #658499)
ui.skin_part(position, ui.part.INCREMENT, #638c81)
free(position)
```

### Skin text selection and composition

Use the same text-editing parts on a TextBox or TextArea. When a platform
input method is active, the control displays the provisional text within
the caption and underlines it with `COMPOSITION`. The control's value changes
on commit.

An image or ninepatch `CARET` uses its source width. An image or ninepatch
`COMPOSITION` uses its source height for the underline. Solid paints use a
one-pixel stroke. A focused editor scrolls to keep the caret's full width
visible within its text area whenever it fits.

Arrow keys follow the displayed text and the editor keeps combining accents
and emoji sequences together when you select or delete them.
Selected line breaks use the selection skin at the visual edge of each line,
including empty lines and right-to-left paragraphs.

```blit
import ui

field := ui.textbox("Search")
ui.skin_part(field, ui.part.SELECTION, #46618c, state = ui.state.SELECTED)
ui.skin_part(field, ui.part.CARET, #ecf4ff, state = ui.state.FOCUSED)
ui.skin_part(field, ui.part.COMPOSITION, #77c9b7, state = ui.state.FOCUSED)
free(field)
```

## Retained UI / UI interaction

### Respond to a button

Connect the signal before activating the button. This prints `Ready` without a mouse click.

```blit
import ui

play := ui.button("Start")
fn begin()
    print("Ready")
end
play.pressed.connect(begin)
ui.activate(play)
free(play)
```

### Open a confirmation dialog

Keep the dialog in the same tree as its opener. The Update button lives inside
the modal, and closing the dialog returns focus to Settings.

```blit
import ui

settings := ui.button("Settings")
confirm := ui.button("Update")
dialog := ui.dialog(children = [confirm], title = "Apply settings?", size = vec2(220, 100))
root := ui.vbox([settings, dialog])

fn open_settings()
    ui.open_popup(dialog)
end

fn apply_settings()
    ui.close_popup(dialog)
end

settings.pressed.connect(open_settings)
confirm.pressed.connect(apply_settings)
ui.focus(settings)
ui.activate(settings)
assert(ui.popup_open(dialog))
ui.activate(confirm)
assert(ui.focused() == settings)
free(root)
```

### Open a movable tool window

Set a starting offset and resize limits with `ui.style`. Call `ui.update`
and `ui.draw` on the root during the game's normal frame loop so the title
bar, close control and resize handle receive pointer input. The hover state
follows the relocated chrome on the frame a move or resize ends.

```blit
import ui

tools := ui.window(ui.button("Refresh"), title = "Tools", size = vec2(160, 100))
ui.style(tools, offset = vec2(20, 16), minimum = vec2(120, 80), maximum = vec2(260, 160))
ui.skin_part(tools, ui.part.RESIZE, #5a86aa)
ui.skin_part(tools, ui.part.RESIZE, #83b7d6, state = ui.state.HOVERED)
desktop := ui.panel(tools)
ui.open_popup(tools)
ui.layout(desktop, size = vec2(400, 240))
assert(ui.bounds(tools) == rect(20, 16, 160, 100))
free(desktop)
```

### Attach a tooltip with custom content

Build the tooltip from retained nodes and attach it to the control. The owner
keeps the tooltip alive. In a window, call `ui.update` and `ui.draw` on the
containing root each frame to show it on hover.

```blit
import ui

scan := ui.button("Scan")
help := ui.tooltip(ui.vbox([ui.label("Scan this folder"), ui.label("Includes its subfolders")], spacing = 4))
ui.skin_part(help, ui.part.POPUP, #304561)
ui.set_tooltip(scan, help, delay = 0.4)
assert(ui.parent(help) == scan)
free(scan)
```

### Move a payload between controls

A source supplies data and a destination decides what to do with it. This
example calls the same callbacks as pointer drag and drop. In a window, call
`ui.update` and `ui.draw` each frame to let the user drag the Asset button.
For a programmatic drag, move focus to a destination and press Enter or the
gamepad south button. Editable destinations can receive a drop while normal
text editing is paused.

Use `ui.part.DROP_INDICATOR` with `ui.state.DRAG_ACCEPTED` and
`ui.state.DRAG_REJECTED` to style each outcome. The indicator paints over the
destination's focus skin and follows the target's clipping. For insertions,
ListView and TreeView use the image or ninepatch region's height, and GridView
uses its width, up to the size of the cell. Color-only insertion markers are
three logical pixels thick.

```blit
import ui

asset := ui.button("Asset")
slot := ui.button("Empty")
root := ui.hbox([asset, slot], spacing = 12)

fn get_data(source : ui_node, item : any) -> string
    return ui.text(source)
end

fn put_data(target : ui_node, payload : string, position : vec2)
    ui.set_text(target, payload)
end

ui.drag_source(asset, get_data)
ui.drop_target(slot, on_drop = put_data)
ui.layout(root, size = vec2(210, 44))
assert(ui.start_drag(asset))
assert(ui.drop_at(slot) and ui.text(slot) == "Asset")
free(root)
```

### Transfer a collection item by ID

Five-argument drop callbacks receive a stable item ID and a placement derived
from the visible rows. Pass those values to `ui.can_move_item` and
`ui.move_item`. Use `ui.tree_drop_target` to query a point directly over a
tree row, or `ui.collection_drop_target` to include gaps and empty space.
Disabled tree rows offer before and after placements. This example moves item
10 before item 20 through the same callbacks that handle a pointer drop.

```blit
import ui

source := ui.listview()
target := ui.listview()
ui.set_items(source, [{id := 10, text := "Beacon"}], item_size = vec2(90, 24))
ui.set_items(target, [{id := 20, text := "Radio"}], item_size = vec2(90, 24))
root := ui.hbox([source, target], spacing = 12)
ui.style(source, size = vec2(100, 80))
ui.style(target, size = vec2(100, 80))

fn get_item(origin : ui_node, item : any) -> any
    return {origin := origin, id := item}
end

fn accept_item(destination : ui_node, payload : any, point : vec2, item : any, placement : string) -> bool
    return ui.can_move_item(payload.origin, payload.id, destination, item, placement)
end

fn move_item(destination : ui_node, payload : any, point : vec2, item : any, placement : string)
    ui.move_item(payload.origin, payload.id, destination, item, placement)
end

ui.drag_source(source, get_item)
ui.drop_target(target, accept_item, move_item)
ui.layout(root, size = vec2(220, 80))
box := ui.bounds(target)
assert(ui.start_drag(source, item = 10))
assert(ui.drop_at(target, vec2(box.x + 12, box.y + 5)))
ui.layout(root, size = vec2(220, 80))
location := ui.collection_drop_target(target, vec2(box.x + 12, box.y + 5))
assert(location.id == 10 and location.position == "before")
free(location)
free(root)
```

### Open a nested menu

Commands are ordinary nodes. Connect the command's `.pressed` signal while
the containing menu owns its lifetime. A disabled command stays in the menu
and is skipped during navigation.

```blit
import ui

forest := ui.menuitem("Forest")
recent := ui.menuitem("Recent", ui.popupmenu(forest))
file := ui.menuitem("File", ui.popupmenu([recent, ui.hseparator(), ui.menuitem("Save", enabled = false)]))
bar := ui.menubar(file)
selected := false

fn open_forest()
    selected = true
end

forest.pressed.connect(open_forest)
ui.activate(file)
ui.activate(recent)
ui.activate(forest)
assert(selected and ui.focused() == file)
free(bar)
```

### Choose a local folder

Register a `.submitted` callback to receive the folder path. In folder mode,
activating the dialog with no selected row accepts the folder currently shown.

```blit
import path
import ui

picker := ui.filedialog(directories = true)
root := ui.panel(picker)
destination := ""

fn store_folder(location : string)
    destination = location
end

picker.submitted.connect(store_folder)
ui.open_popup(picker)
ui.activate(picker)
assert(destination == path.resolve("."))
free(root)
```

## Layered scenes

### Give a scene its own file

Save this first block as `menu.bl` beside `main.bl`. The layer prints a message when it enters or leaves the stack.

```blit menu.bl
fn enter()
    print("Open menu")
end

fn exit()
    print("Close menu")
end
```

### Find and close a unique menu

Run this file with `blit main.bl`. Use `scene.get` when a screen has a single instance and you want to find it from another part of the game. The handle belongs to the scene manager.

```blit main.bl
import scene

scene.add("menu.bl", layer = 10)
scene.flush()
menu := scene.get("menu.bl")
if menu != nil then
    scene.remove(menu)
end
scene.flush()
```

### Keep gameplay on screen while a menu takes input

Give the world a lower layer than the menu. Setting `input_enabled` to
false masks input within the world, including action queries and retained UI
interaction. The world still draws and updates. Use `active = false` if the
world should also stop updating, or `visible = false` to hide its draw layer.

Save the next block as `world.bl` beside the `menu.bl` shown above.

```blit world.bl
fn update(delta : number) -> void
    print("World tick")
end
```

### Open and close the overlay

This host opens the menu, drives one world update and restores world input
when the menu closes. In a game with the automatic lifecycle, the runtime
drives scene updates and draws for you.

```blit layered-menu.bl
import scene

world := scene.add("world.bl", layer = 0)
menu := scene.add("menu.bl", layer = 10)
scene.configure(world, input_enabled = false)
scene.flush()
scene.update(0.016)

scene.remove(menu)
scene.configure(world, input_enabled = true)
scene.flush()
scene.remove(world)
scene.flush()
```

When moving between levels, use `scene.replace` to replace a single world
instance. HUD and overlay layers can stay in place. To animate the change,
render the old and new views to separate canvases and composite them with
`scene.transition`, as shown below.

## Layered scenes / Canvas transitions

### Preview a wipe

Run this block on its own. Change the progress from 0.5 to 0.8 to reveal more of the second canvas.

```blit
import window
import draw
import canvas
import scene

window.create(320, 180, "Wipe")
a := canvas.create(320, 180)
b := canvas.create(320, 180)
draw.target(a)
draw.clear(#1488ff)
draw.target(b)
draw.clear(#ff6237)
draw.target(nil)

fn draw()
    draw.clear(#101113)
    scene.transition(a, b, 0.5,
        style = scene.transition_type.WIPE)
end

fn exit()
    free(a)
    free(b)
end
```

## Localization

### Choose a plural form

Compare the English categories for one item and several items. This works without a translation file.

```blit
import locale

print(locale.plural(1, language = "en"))
print(locale.plural(3, language = "en"))
```

### Insert a player name

Save the JSON catalog below as `en.json` beside your script. This prints `Welcome, Ada.`

```blit
import locale

locale.load("en.json")
locale.use("en")
values := { player := "Ada" }
print(locale.text("greeting", values))
free(values)
```

### Count crates

Use the same `en.json`. Passing a count selects the message form and fills the count placeholder.

```blit
import locale

locale.load("en.json")
locale.use("en")
print(locale.text("crates", count = 1))
print(locale.text("crates", count = 4))
```

## Text

### Clean a player name

Trim outside whitespace before converting to uppercase.

```blit
import text

name := text.trim("  scout  ")
print(text.upper(name))
```

### Edit a menu list

Split the labels into an owned array and join them again with a different separator.

```blit
import text

items := text.split("Play,Options,Quit", ",")
print(text.join(items, " / "))
free(items)
```
