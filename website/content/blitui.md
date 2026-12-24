# Getting Started

## Designer overview

BlitUI is a visual editor for retained game interfaces, included in the {{sdk}}. It saves your layout and styling as reusable blueprint assets that you can load from ordinary Blit code.

### Find your way around

- **Blueprints** lists the saved interfaces and reusable components in your project. Double-click an entry to open its document tab.
- **Hierarchy** shows the controls and their parents, including linked components, tooltips and row templates.
- **Preview** displays the selected interface at a logical resolution. Use the toolbar to select, pan, zoom, fit and inspect its layout.
- **Properties** shows the selected control's options, resources, style and layout. The toolbar's **Properties** button opens the blueprint's public data editor.

### Design and test

Select a control in the hierarchy or canvas, edit it, and save the blueprint. Use **Play** to try controls in an interactive preview, then **Stop** to return to editing. The preview uses the same retained UI system as your game.

[Your first interface](/tools/blitui/docs/your-first-interface/) walks through a small menu. [Loading and instancing](/tools/blitui/docs/loading-and-instancing/) explains how to use the result at runtime.

## Your first interface

Create a small menu with a container, a caption and a button. You can build the whole interface in the Designer and handle the button in Blit.

### Create the blueprint

1. Open a project with `blitui`. Choose **File → New blueprint** and save the new asset as `assets/ui/pause.ui`.
2. Use **Add** in Hierarchy to create a VBox. Add a Label and a Button as its children.
3. Set the Label's text to Paused and the Button's text to Continue. Name the Button `resume`.
4. Adjust the container spacing and child alignment. Use Layout guides to inspect the result and Play to test the button.
5. Save, then run `blitui check assets/ui/pause.ui` from your project directory.

### Connect the button

Run this example from your project after creating the blueprint above. The root owns the named button.

```blit
import ui

menu := ui.load("assets/ui/pause.ui")
menu.nodes.resume.pressed.connect(fn()
    print("Continue")
end)
ui.activate(menu.nodes.resume)
free(menu)
```

In a game, call `ui.update(menu)` while the interface accepts input and `ui.draw(menu)` to render it. See [Signals and game logic](/tools/blitui/docs/signals-and-game-logic/).

## Project workspace

BlitUI discovers assets from the nearest Blit project manifest. Keep your blueprints, images, themes, fonts and shared definitions in the same project.

### Open a project or asset

Run one of these commands from your project.

```sh
blitui
blitui assets/ui/pause.ui
```

All authored resource paths are relative to the directory containing `blit.project`. Open multiple blueprints in tabs without losing their unsaved edits. In Resources, filter by path, name or type. Use **File → Import image or font…** to copy an outside resource into the project.

### Repair and validate resources

A blueprint can be saved as an authoring draft when a resource is unresolved. The missing reference remains in the draft, allowing you to locate or relink it later. The Designer presents a warning.

Use `blitui check` for strict validation of a saved blueprint, including runtime construction and dependencies. Repair all missing resources and rebuild dependent blueprints before running or publishing. Use **View → Refresh project assets** after editing resources outside the Designer.

# Layout & Controls

## Control reference

BlitUI exposes the retained UI controls through the Add dialog. Choose a control for the behavior you need, then set its properties and arrange it in the hierarchy.

### Choose a control

- Labels, rich captions, Images, AnimatedImages and TextureButtons display text and artwork.
- Buttons, CheckBoxes, Sliders and OptionButtons provide interactive values and signals.
- VBox, HBox, Grid, flow, scroll and split containers arrange children.
- ListView, GridView and TreeView display collections with stable item IDs and optional reusable row templates.
- Dialogs, Windows, PopupMenus and Tooltips handle overlays.

Use the Add dialog's search and categories to find more controls. The registry is also available from Blit.

```blit
import ui

info := ui.control_info(ui.control.MENUITEM)
print(info.constructor)
free(info)
```

[Standard Library UI reference](/stdlib/next/ui/) lists the constructors, properties and signals.

## Containers and alignment

Containers calculate the positions and sizes of their children. Use a container for an interface that needs to remain orderly as content, text or screen size changes.

### Choose a layout

Place rows in an HBox, columns in a VBox, equal cells in a Grid and wrapping content in a flow container. Set spacing, padding and each child's minimum size.

In an HBox, child horizontal alignment controls where the entire group sits along the horizontal axis. In a VBox, child vertical alignment does the same along the vertical axis. START, CENTER and END position the group, while STRETCH distributes spare space among eligible automatic-size children. The other axis controls each child across the flow.

### Adjust individual children

The child's Horizontal and Vertical fields control its placement in its parent. Use Inherit or reset to follow the container's child defaults. Text HAlign and VAlign instead position text within the selected control.

Turn on Layout to inspect bounds, padding and anchors. Use the center move grip on independently positioned controls, and the resize handles or the Inspector to change dimensions. Flow and grid children are arranged by their containers.

## Parenting and shadows

Any ordinary control can own other controls. Create an Image inside a Button,
a Label inside another Label or an AnimatedImage inside an Image. Drag a row
in the hierarchy onto its new parent to reparent it. Drag between rows to
reorder siblings. Undo and redo restore hierarchy changes. Ordinary controls
place their children freely using offsets and alignment. Containers arrange
their direct children according to their layout rules.

Set a control's **Layer** in Layout to a signed integer. Negative layers
appear behind layer zero, positive layers appear in front, and equal layers
follow sibling order. A child with a negative layer also appears behind an
ordinary parent control, such as its parent Image. A container's backdrop stays
below its children. Enter the value or click away to commit it. Reset restores
zero. Layer changes affect painting and hit testing without changing layout.

Select a Label and expand **Text Shadow** in Properties. Choose Shadow Color
with the existing RGBA picker and enter the signed X and Y Shadow Offset.
Alpha zero disables the shadow and both offset components default to one.
Shadows use the same texture or scalable font as the foreground text and
leave its layout size unchanged. Reset removes the authored override, while
explicit offsets such as `vec2(0, 0)` remain preserved in saved documents.

```blit
import ui

label := ui.label("Ready", size = 22)
ui.style(label, shadow_color = #000000a0, shadow_offset = vec2(2, 2))
child := ui.label("Online", size = 12)
ui.style(child, offset = vec2(0, 28))
ui.add(label, child)
free(label)
```

### Edit colors

Open any color swatch in Properties, the Theme Editor or rich text editor.
Choose RGBA 255, RGBA 1.0, HSV or HSL. Each channel has a slider and an editable
numeric field; the hex field accepts six- or eight-digit colors. HSV and HSL
use degrees for hue and percentages for the remaining channels. The selected
mode is remembered across Designer sessions without changing the document.
Switching modes preserves the exact RGBA bytes, while actual color changes
update the canvas and participate in undo and redo. Hue is retained while
adjusting gray or transparent colors.

## AnimatedImage

Add AnimatedImage from the Graphics category. Its Animation section contains
the initial animation, **Edit Animations**, Autoplay and Speed. Its appearance
and layout use the same image fitting and styling options as Image. A new
control has an empty `default` animation.

### Author frames

1. Open **Edit Animations**. Select a named clip or use the name controls to
   add, rename, duplicate or delete it.
2. Browse to a source image. In Existing slices, choose named image regions
   from project enums. In Grid slicing, enter the cell width, height, X/Y
   offsets and X/Y spacing to overlay complete cells on the image.
3. Click frames, Ctrl-click to toggle, Shift-click to select a range or use
   Select all and Clear. Add the selected frames. Repeat with another source
   image to make a mixed-image animation.
4. In the frame strip, drag selected frames to reorder them, use Ctrl+D to
   duplicate selected references and Delete to remove them. Right-click for
   duplicate, remove and duration commands. Scroll horizontally for long clips.
5. Set FPS, Loop and optional per-frame duration in milliseconds. Zero uses
   the FPS interval. Use the preview Play, Pause, Stop, Restart and slider
   controls to inspect the selected animation.

The canvas reflects animation edits immediately. Each edit participates in
undo and redo. Preview playback leaves saved playback settings and document
history unchanged. Save the blueprint to keep the changes. The image resource
catalog includes the frame dependencies, so missing assets can be repaired
through the normal project resource workflow.

### Use an AnimatedImage in code

The loaded control owns its playback instance. Two controls can share the
same editable definition with independent speed, selection and frame position.
Its intrinsic size is the largest width and height across its definition.
An empty clip is safe to select and play and draws nothing. Nonlooping playback
emits `animation_finished()` once and holds its last frame until stopped or
restarted.

```blit
import ui
import image
import animation

sheet := image.create(32, 16, #78b9a0)
regions := animation.grid_regions(image.size(sheet), vec2(16, 16))
definition := animation.sequence()
animation.set_clip(definition, "default", regions, fps = 6, source = sheet)
free(regions)
free(sheet)
a := ui.animatedimage(definition, autoplay = false)
b := ui.animatedimage(definition, speed = 0.5)
free(definition)
animation.play(a.animator, "default")
a.animation_finished.connect(fn()
    print("Animation completed")
end)
root := ui.hbox([a, b])
free(root)
```

See the [Sprite animation reference](/stdlib/next/animation/) for playback,
frame editing, shared definitions and querying animation state.

## Responsive layouts

Choose a logical size strategy based on your game and the space the interface needs. A fixed logical viewport scales or clips that resolution, while responsive logical layouts have room to rearrange their contents.

### Allow the layout to adapt

Use HBox and VBox for simple rows and columns, flow containers when items should wrap, and scroll containers when content should remain accessible in a smaller area. A fixed-column grid maintains its column count. Give labels room to wrap or shrink and use content fitting where appropriate.

Test multiple preview widths and heights before publishing. Check long captions and the smallest size you intend to support.

### Separate the UI from gameplay

A pixel-art game can use a lower logical resolution than its interface. This example configures a separate UI viewport.

```blit
import ui
import window

window.create(1280, 720, "Survey", 160, 90, scale = window.scale.PIXEL_PERFECT)
ui.set_viewport(640, 360, scale = window.scale.PIXEL_PERFECT, filter = window.filter.NEAREST)
```

Call `ui.reset_viewport()` to return to the gameplay viewport. A fixed UI viewport with pixel-perfect scaling still has a fixed logical size. Choose a responsive layout when the available logical area should change.

## Input and focus

Use interactive preview to test how controls react to pointer input, the keyboard and focus. In your game, update the owning UI tree before drawing it each frame.

### Test your controls

Use a Button for a press action or a Toggle and Slider for persistent values. Check keyboard focus order and test disabled controls and menus. A popup or dialog may handle input above the rest of the interface.

Input coordinates are mapped through the UI viewport when one is configured. Use `ui.focus` to explicitly set focus where needed, and connect a control's signals for its action.

### Runtime update

`ui.update(root)` processes input for the tree, and `ui.draw(root)` renders it. Both accept optional positioning and size. Keep the same root and coordinate space for update and draw.

# Reusable Components

## Creating components

A reusable component is a saved blueprint linked into another blueprint. Author its internal controls once, then configure individual linked instances directly in the inspector.

### Build and reuse a slot

Create a slot blueprint with an Image, Label and Button. Define the public data and internal bindings it needs. Save the slot and open your inventory blueprint. Drag the slot from Blueprints into a suitable parent in the hierarchy.

The slot maintains its own named-node scope. Two instances can have the same internal node names. Select each instance to configure its public properties, name, root layout and styling.

### Manage source changes

Edit the slot in its own tab when you need to change its layout. Saving a source rebuilds affected saved blueprints. Use **File → Rebuild linked blueprints** after changes made outside the Designer.

Instance overrides are independent. The reset arrow restores a source default and allows future default changes to propagate. A reusable component can itself contain linked components. The Designer checks for dependency cycles.

## Public properties

Public properties describe the data a component accepts. Define their names, types and default values in the Designer so that each instance can customise the same layout.

### Define the contract

Open the source blueprint and choose **Properties** in the toolbar. Add a property and select its type, such as String, Number, Bool, Color, Vec2, Rect, Enum, Dict, Image, Image Slice or Resource. Give it a default value and an optional description. Use the Array modifier when the property holds multiple values of the selected type.

Apply the changes and save. Select an instance and edit its public values in the inspector. Modified values can be reset to the source value.

### Update the data from Blit

For example, the Lantern Reach slot exposes a `button_label` string. Assigning the property updates the bound button automatically. The [property member access](/tools/blitui/docs/property-member-access/) guide includes a runnable example. Use [visual data binding](/tools/blitui/docs/visual-data-binding/) to decide which controls receive public values.

## Enums and image slices

Use authored enums for a known set of choices, such as item kinds. A member can also carry an image reference and a source region from an atlas.

### Create an enum

Open **Properties → Enums** to define a local enum, add members and optionally associate images. Use the texture region editor to select each member's slice. In Properties, add a value of type Enum and select its schema and default member.

An enum can also come from a shared definition. The Inspector shows available members visually, including image previews when supplied.

### Bind an image

Choose an enum-valued field in an Image control's binding picker. The picker offers the compatible enum-to-image conversion when its data has an associated image. Changing the public enum value then updates the bound image automatically.

For runtime selection, see [Enum member access](/tools/blitui/docs/enum-member-access/).

## Dictionaries and arrays

Dictionary schemas describe named fields, with types, defaults and optional nested schemas. Array properties hold multiple values of one authored type.

### Edit records

Define a dictionary on the blueprint's Dictionaries tab or import a shared schema. Add fields such as name, quantity and item kind. Set a public property's type to Dict and select its schema. Enable Array to store a sequence of these records.

Open a property's value editor to add and edit records. The six-dot icons are drag handles. Click and hold a handle, then drag the item upward or downward. The insertion gap indicates where the row will land. You can also duplicate or remove a row, or use the movement buttons.

Apply commits the changes as one undo step. Undo and Redo restore the authored values, order and relevant selection. OptionButton choices and collection sample items use the same ordered editor.

### Read and replace at runtime

Dictionary and array reads are owned snapshots. Modify the snapshot, assign the entire property to copy it back, and free the snapshot. The operation updates bound controls.

See [Property member access](/tools/blitui/docs/property-member-access/) and [Ownership and lifecycle](/tools/blitui/docs/ownership-and-lifecycle/).

## Shared definitions (.blitdefs)

A shared definitions asset contains enum and dictionary schemas used across several blueprints. Use it when several components need to agree on the same item kinds or data fields.

### Create and import a resource

1. In the Designer, choose **File → New shared definitions…** and save a `.blitdefs` asset inside your project.
2. Define the enum or dictionary schemas. Associate images with enum members where appropriate.
3. Open a blueprint's Properties editor and use its Shared tab to import the resource.
4. Select the imported schema when creating properties.

Definitions have stable identities, so renaming or reordering members preserves references and their image associations. Removing a definition that is still in use requires repairing those references.

### Update dependents

When you save the resource, the Designer rebuilds dependent blueprints. Use the workspace rebuild command after editing externally. Strict validation and publishing check dependency revisions. Shared definitions describe reusable schemas and choices. Store changing gameplay data in your game code or save data.

## Visual data binding

Bind public component data to compatible control or linked-instance properties in the Designer. A binding is a structured reference to a source value, field or array element.

### Connect a control

Select a Label and click the link button beside its text property. Choose a public property or nested field. The picker lists compatible values and conversions, including number-to-text and enum-to-image.

For an array, select the index and then a field of its record. The bound row shows the reference, such as `items[8]`. Use the same picker to remove it.

### Connect reusable components

Select a linked child and bind one of its public properties to data exposed by its parent blueprint. Lantern Reach uses this technique to fill forty independent slots from one array of inventory records.

Bindings are one-way. Changing the root data updates the targets. A control's interactive change can notify game code with a signal, and game logic can then update its public data.

## Custom signals

Expose a typed public signal on a component so the surrounding game can respond to its actions without reaching into its internal hierarchy.

### Forward an event

Open **Properties → Signals**, add a signal and define its typed parameters. Choose an internal named control and an available built-in event as the forwarding source. Bind each public parameter to compatible component data.

For an item card, forward its internal button's pressed signal to an `item_selected` event carrying the current item dictionary.

### Connect from the game

Use `ui.component_signal(component, "item_selected")` to obtain the borrowed public signal and connect an ordinary Blit callback. The signal and its connections belong to the owning instance. See [Signals and game logic](/tools/blitui/docs/signals-and-game-logic/) for an example.

# Visual Design

## Themes and control states

A theme stores shared appearance rules for controls. Assign the same theme to a menu, HUD or other interface to keep its typography, palette and artwork consistent.

### Design a theme

Choose **File → New theme** and save a `.uitheme` asset. Select a control kind and edit its style, palette and paint rules. Use a named variation for controls that need a particular look. The preview shows example content for the selected control, and Test controls lets you try interactive states.

Choose the parts and states appropriate to the chosen control, for example a Button's background while hovered, pressed or disabled. Open the color swatch and enter an exact six- or eight-digit hexadecimal color when needed.

### Inherit and override

Assign the theme to a root to apply it to its descendants. Controls can use their inherited values or override a style in the Inspector. Reset a property to return to its inherited value.

## Nine-patches and image slices

Use image slices to reuse artwork from the same atlas. A nine-patch lets a panel or button grow while preserving its corner artwork.

### Choose the artwork

On an image or paint row, browse to a project texture. Choose **Edit Region** or **Region & patch…** to select the source rectangle. Drag the border guides to mark the nine-patch edges, choose the fill behavior and inspect the preview at several sizes.

An enum member can also reference an image slice. Choose the same region editor from its image property.

### Style controls

Assign a nine-patch to a suitable theme part or control property. Set the control's padding and minimum size to leave enough room for the patch borders and its content.

## Texture Font Editor

A texture font uses glyph artwork from a bitmap. BlitUI can detect glyph regions and create a portable texture-font resource.

### Import and inspect glyphs

Browse to a font PNG from an Inspector or theme font field. The Texture Font Editor opens with the source selected. Use flood-fill detection to identify glyph regions and map them to characters. Inspect the detected glyphs and adjust regions or spacing as required.

Apply writes the texture font descriptor alongside the source PNG and assigns the resource. Keep both with your project.

### Keep text crisp

An unspecified font size preserves the texture font's native dimensions, provided no positive size is inherited. Set a positive font size to scale it proportionally. Character and line spacing can be negative to tighten the layout. Use text HAlign and VAlign to position captions inside the control.

## Scalable fonts

Use a scalable font when text needs to remain legible at different sizes or when a bitmap font cannot cover the required characters.

### Choose text styling

Browse to a supported font resource in the project, assign it to a control or theme, and set its font size, color and text alignment. Check long localized strings and any fallback glyphs in the game.

### Measure and check coverage

A font handle from `font.default()` is owned. Free it when you no longer need it.

```blit
import font

face := font.default()
print(font.has_glyph(face, "A"))
print(font.measure("Lantern Reach", size = 24))
free(face)
```

[Fonts and text](/docs/next/interfaces/fonts-and-text/) covers drawing and measuring text from Blit.

# Runtime Integration

## Loading and instancing

A saved UI blueprint becomes a retained control tree when loaded. Prepare a definition once if you want to create several independent instances of it.

### Load an interface

Call `ui.load(path)` to prepare and instantiate in one call. To create several copies efficiently, use `ui.blueprint(path)` and `ui.instantiate(definition)`.

This runnable example uses the Lantern Reach inventory blueprint in its project.

```blit
import ui

template := ui.blueprint("assets/ui/inventory.ui")
first := ui.instantiate(template)
second := ui.instantiate(template)
free(template)
assert(first.nodes.slot_01 != second.nodes.slot_01)
free(first)
free(second)
```

### Manage the trees

Each root owns its children and current property data. The prepared definition is owned separately and may be released once your instances are created. Draw and update the owning root, and free it when its screen closes.

## Named node access

Named controls make authored interfaces accessible to Blit code. Give a control a meaningful name in the Designer and save its blueprint.

### Follow a scope

A known `ui_node` exposes its named controls through `.nodes`. Linked components maintain their own scope, so access their child controls through a second `.nodes` view.

This example uses the Lantern Reach inventory from its project.

```blit
import ui

pack := ui.load("assets/ui/inventory.ui")
slot := pack.nodes.slot_01
print(slot.nodes.choose.text)
free(pack)
```

### Dynamic lookups and editor support

Use the explicit `ui.find(root, name)` for a name held in a variable. It searches the subtree in insertion order and returns a borrowed node or nil. Use linked scopes and unique names to avoid ambiguity.

BlitLS uses saved blueprint metadata for completion and navigation when it can resolve the loaded asset. See [BlitLS](/tools/blitls/).

## Property member access

Read or assign a declared public property with `.properties` on a typed UI node. Assignments copy the value into the component and update its bound controls.

### Assign a value

In the saved Lantern Reach inventory, the first slot exposes a public button caption. Run this from its project root.

```blit
import ui

pack := ui.load("assets/ui/inventory.ui")
slot := pack.nodes.slot_01
previous := slot.properties.button_label
slot.properties.button_label = "Selected"
assert(slot.nodes.choose.text == "Selected")
slot.properties.button_label = previous
free(pack)
```

### Edit a collection property

The inventory exposes an array of item records. Read the array into an owned variable, modify the copy and assign the whole property back.

```blit
import ui

pack := ui.load("assets/ui/inventory.ui")
items := pack.properties.items
items[0].caption = "Ember x12"
pack.properties.items = items
assert(pack.nodes.slot_01.nodes.caption.text == "Ember x12")
free(items)
free(pack)
```

For a dictionary property the same rule applies. Retrieve the snapshot into a variable, modify its field, replace the whole property and free the snapshot. Compatible dictionaries can be constructed in ordinary Blit without repeating the UI schema.

The intermediate `.properties` qualifier cannot be stored on its own. Nested writes directly through a property, such as `slot.properties.item.quantity = 12`, are rejected. Use the whole-property assignment or `ui.set_property`. Dynamic names use `ui.get_property(node, name)` and `ui.set_property(node, name, value)`.

## Enum member access

Read a local or shared authored enum member through the complete `.enums.Type.Member` path of a typed UI node. The returned string carries the member's stable identity.

### Use a literal member

This runnable example uses the first inventory slot from Lantern Reach.

```blit
import ui

pack := ui.load("assets/ui/inventory.ui")
slot := pack.nodes.slot_01
items := pack.properties.items
items[0].kind = slot.enums.ItemKind.Shell
pack.properties.items = items
assert(items[0].kind == ui.enum_value(slot, "ItemKind", "Shell"))
free(items)
free(pack)
```

The bound image uses the selected member's associated slice. An authored enum property can be assigned a compatible member directly.

### Dynamic enum names

For computed type or member names, or a dynamically typed receiver, use `ui.enum_value(node, type, member)`. Member access requires literal identifier names and a statically known `ui_node` receiver. The enum namespace and type qualifiers are read-only and cannot be assigned or used as standalone aliases.

BlitLS can complete these member names and show their descriptions for known saved blueprints. The runtime validates property values when assigned.

## Signals and game logic

Connect a built-in control signal or a component's public signal to ordinary Blit functions. An instance owns its signal connections for its lifetime.

### Respond to a public component action

Run this example in Lantern Reach. It updates the first slot using a shared enum, connects its public signal, then activates the internal button.

```blit
import ui

pack := ui.load("assets/ui/inventory.ui")
slot := pack.nodes.slot_01
items := pack.properties.items
items[0].kind = slot.enums.ItemKind.Shell
pack.properties.items = items
free(items)
ui.component_signal(slot, "item_selected").connect(fn(item : dict)
    assert(item.kind == slot.enums.ItemKind.Shell)
    slot.properties.button_label = "Selected"
end)
ui.activate(slot.nodes.choose)
assert(slot.nodes.choose.text == "Selected")
free(pack)
```

### Respond to user input

In a running game, the same event fires when the player interacts with the button. Use the forwarded signal's typed data in the callback to update game state and write the resulting public properties. The callback's event data is provided by the signal. The signal itself is borrowed from its component.

## Ownership and lifecycle

Blit UI uses owning root nodes, borrowed child nodes and owned snapshots of public collection data. Understanding these lifetimes keeps interface screens reusable and resource cleanup simple.

### Keep track of owners

- Free the root returned by `ui.load` or `ui.instantiate` when finished, unless ownership has been transferred.
- Free a prepared `ui_blueprint` when it is no longer needed. Existing instances retain the required assets.
- Named nodes, child queries and component signals are borrowed. Their owner must remain alive.
- Reads of dictionary or array properties return independent owned snapshots. Free them after use.

The property setter validates and recursively copies collections. It leaves independently created caller values owned by the caller. A component releases its current property data, children and signals with its root.

## Publishing interfaces

Include saved UI resources in your game's project and publish with the same SDK version you used for authoring.

### Check the project

Save the relevant blueprints and shared definitions. Rebuild linked blueprints after external changes. Strictly validate your entry screens.

```sh
blitui check assets/ui/pause.ui
blit build
```

Unresolved authoring references or stale dependency revisions need to be repaired before a strict runtime or publishing check succeeds. Keep the image, theme, font, shared definition and other referenced assets inside the project.

### Test the published game

Run the built package and replay the interface. Test interaction, narrow layouts and your chosen publishing targets. See [Building a game](/docs/next/publishing/build-a-game/) for the native and browser publishing options.

# Examples

## Game HUD

Lantern Reach uses a themed HUD with reusable status meters and bitmap typography. Game code changes the meter values and captions as the player takes damage, casts and rests.

### Build the pieces

Create a status meter from a caption, progress control and value label. Link it twice into a HUD, name the instances and configure their styles. Use ordinary named-node access, for example `hud.nodes.health.nodes.level`, to reach a meter's level.

Organize the UI in containers and keep the HUD's logical dimensions appropriate for your game's window and scaling model.

### Learn the workflow

See [Creating components](/tools/blitui/docs/creating-components/) and [Named node access](/tools/blitui/docs/named-node-access/) for the reusable layout and runtime integration.

## Inventory and equipment

The Lantern Reach field pack renders forty independent item slots from one array of records. The equipment screen uses the same game vocabulary and item artwork.

### Author the inventory

Create a slot blueprint with an item image, caption, button and linked tooltip. Define its typed item dictionary and the public signal when the player selects it. Use a shared item kind enum to associate the item identifiers with image slices.

In the inventory, link the same slot blueprint into a grid. Bind each instance to the corresponding element of the inventory array. Game code can assign a new record or replace the collection to update the visual data.

Use a flow container for the equipment screen so the loadout can adapt to narrower layouts.

### Explore the contract

See [Dictionaries and arrays](/tools/blitui/docs/dictionaries-and-arrays/), [Visual data binding](/tools/blitui/docs/visual-data-binding/) and [Custom signals](/tools/blitui/docs/custom-signals/).

## Settings menu

The Lantern Reach preferences screen combines reusable settings rows with volume sliders, display choices and toggles.

### Build and populate controls

Author a reusable settings row with a label and control. Link it more than once and assign the appropriate captions and values. The source defaults and per-instance overrides make common changes easy.

For an OptionButton, configure its Choices array and initial selection in the Designer. Change or reorder choices using the shared array editor. For changing runtime choices, use `ui.set_choices`, which replaces captions while retaining the control and its signal connections. Supply the desired initial index for an OptionButton. MenuButton uses the same API without a selected index.

### Apply settings

Connect relevant changed and pressed signals to your game's configuration functions. Keep game configuration independent of the visual layout.

## Shop and crafting

The Lantern Reach shop uses a list of items and a reusable detail card. The workshop uses a recipe tree and the same style of detail card to show the current recipe.

### Present dynamic data

Use a ListView or TreeView for the changing catalog. Provide records with stable IDs and captions through `ui.set_items`, keeping the selection identity stable when reordering. Use a shared item enum and a public dictionary on the details card to configure its artwork and text.

### Handle the action

Connect the card's public item selection signal to the relevant purchase or crafting logic. Show a confirmation dialog and update the projection of the game's inventory or resources when the player confirms. The reusable component presents the selected item, while ordinary Blit code owns the money, recipe and inventory rules.

## Lantern Reach

Lantern Reach demonstrates a consistent interface across a main menu, game HUD, field pack, equipment screen, shop, crafting workshop and settings.

### Bring it together

The screens were authored with the Designer and connected through Blit game code. The field pack demonstrates linked slots and nested tooltips. The shop and crafting screens use collection controls, shared item data and reusable detail cards, while the preferences screen demonstrates per-instance configuration and authored choices.

Explore each screen below, or return to the [BlitUI landing page](/tools/blitui/).
