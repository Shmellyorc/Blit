# Blit UI Designer

Run `blitui` from the VS Code or VSCodium integrated terminal. BlitUI checks
the working directory and its ancestors for the nearest `blit.project` and
opens it without the startup chooser. The `ui` section is optional: the
editor discovers blueprints, components, themes and resources by default.
Outside a project, **Open Project** selects a manifest in the native picker,
**Discover in Folder** starts discovery from a folder, and **New Project**
creates `blit.project` in a new project folder. The startup chooser and
**File → Recent projects** list previously opened
manifests. Click a row to select it, then press Enter or **Open Selected
Project**. Double-clicking a row also opens it. You can also pass a directory,
manifest or blueprint at launch.

```sh
blitui
blitui .
blitui /path/to/project
blitui /path/to/blit.project
blitui assets/ui/hangar.ui
blitui check assets/ui/hangar.ui
```

Relative launch paths start from your working directory. Opening a blueprint
discovers its project from the blueprint's own directory. All authored
resource references are relative to the directory containing `blit.project`,
not the directory containing the blueprint. For example, a blueprint at
`assets/ui/screen.ui` can reference `assets/graphics/ui.png` directly. Hover
over the project name to see the active resource root. A malformed canonical
manifest is reported rather than skipped. See [Project manifests](project.md)
for settings, legacy projects and `blit migrate`.
**File → Open blueprint** opens another `.ui` file. **File → New
blueprint** uses a native Save dialog to choose a path inside the project,
then opens an empty draft. Use **Add** to choose its first control or linked
component, then save to write the file. Deleting the root clears the draft
and can be undone. When switching away from unsaved edits, choose **Keep
drafts and switch** to checkpoint them for later recovery, or cancel.
The asset and blueprint browsers discover the files covered by the project's
manifest.
Click a blueprint once to select it; double-click it or press **Enter** to
open it. If it already has a tab, BlitUI switches to that tab without
discarding changes in other documents.

Use `blitui check FILE.ui [--root PROJECT]` for a read-only validation of a
saved blueprint without a window. This reports a failing dependency chain
or any runtime construction error. Use a blueprint path relative to the
current directory, or relative to the explicit directory passed as `--root`.

The blueprint and resource browsers, hierarchy, and property inspector show
a scrollbar when their contents overflow. Drag the thumb or use its step
buttons. Wheel scrolling and keyboard selection update the thumb position.

Open multiple blueprints in document tabs. Select a row in **Hierarchy**
to inspect the control and its exposed names. Expand an inspector section
to edit its values directly. Press Enter to commit single-line text and
component fields. Use the row’s reset arrow to remove its authored override.
The Layout section of a flow container exposes `child_horizontal` and
`child_vertical`. Set an HBox's `child_horizontal` to END to align its
children together at the right edge. Set a VBox's `child_vertical` to END
to align its children together at the bottom. CENTER positions the group in the middle
and STRETCH distributes spare space to eligible automatic-size children.
Across the flow direction, the field sets individual child alignment.
Choose Inherit on a child's alignment (or reset it) to follow the container
or theme default. An authored START remains an explicit choice. Horizontal
and vertical still control the selected node's placement in its parent.
The Style section's text HAlign and text VAlign controls position the
caption within its own control. The saved properties are `text_align`
and `text_valign`.
**Edit text runs** opens the Label’s rich text editor directly from its property row.
The Choices property on OptionButton and MenuButton opens the array editor.
Enter captions, add, duplicate or remove rows, and drag the six-dot handle
between rows to change their order. Use the arrow buttons for keyboard or
single-step reordering. OptionButton's Selected property chooses an initial
caption. Reordering choices preserves the selected caption's identity.
ListView, GridView and TreeView use the same editor for sample item records
with stable IDs. TreeView also exposes parent IDs and initial expansion.
Apply commits the array with a single undo step. Cancel discards the draft.
Texture rows show a thumbnail and offer **Browse** and **Edit Region**.
Browse opens a filtered native picker in the assigned
resource's folder, the last folder used for that kind in this project, or
the project root. Choose files inside the project; the editor does not
silently import external paths. Font rows and theme font editors also accept
PNG texture fonts. A texture font uses its native cell dimensions when no
positive font size is inherited or authored. Set a positive font size to
scale proportionally to the font's native height. Choosing a PNG opens the Texture Font Editor with the
source selected. Spacing and line spacing can be negative to tighten glyph
and line placement. Apply writes a new texture font resource alongside the PNG
and assigns it to the property. You can also drag a resource onto a
compatible property row in the inspector. Drop an image onto a ninepatch
property to open the shared region and patch editor. Resources are referenced
relative to the project, so the blueprint and texture may live in different
folders. Use the box above the **Resources** grid to filter by path, name, or
type, or expand **Folders** in the dock to browse a directory and its
descendants. Image tiles show a thumbnail and the source dimensions. The
editor checks for changes when you return to its window and refreshes cached
images when their file metadata changes while you work. Use the refresh
arrow to rescan immediately, including after a same-size image replacement.
Drag a project image to the design canvas to create an
Image under a control, or onto an Image to replace its texture.
Drop on the explicit inspector row to edit a TextureButton state or a patch.
Edit a linked component in its own tab.

To copy an external image or font into the project, use **File → Import image
or font…** and confirm a destination inside the project. Choosing an existing
project file reports its path without copying it. Dropping one image or font
from the desktop uses the same confirmation dialog; cancel it to leave the
project untouched.

Use the Label's **text_runs** property to color individual runs of text.
Select a run to edit its caption. Clear **Theme color** to choose a color
with the swatch. Use **Add**, **Remove**, **Up**, and **Down** to edit run
order, then choose **Apply** to update the preview. Applying **text_runs**
replaces **text**. Apply **text** to enter a plain caption again.

Color pickers accept an exact six- or eight-digit hexadecimal color in the
field next to the swatch. Click an RGBA channel label to enter its numeric
value from 0 to 255. Enter applies the value and Escape cancels the entry.
The sliders remain available, with one-unit Left and Right keyboard changes
when a channel slider is selected.

Use **Add** to insert a retained control or a linked component. Expand control
categories or type in **Search** to filter them, then press Enter to insert
the selected match. The star pins a favorite; the **Favorites** and **Recent**
filters use your local profile across editor sessions. Drag a child
row above, below or inside another hierarchy row to reorder or reparent it.
Use **Find** or Enter in the Hierarchy search to reveal the next matching
node by name, kind, or reference. Use F2, a double-click, or the hierarchy
context menu to rename a local node. Enter commits and Escape cancels. A node
name is separate from its exposed references. **Make root** promotes a child
that can contain the old root; **Change type** rejects incompatible authored
data instead of discarding it. Every control can parent another control; ordinary controls use free
positioning, and containers retain their own arrangement rules. Reparenting
between freely positioned parents preserves the rendered position where the destination layout permits it.
Drag a blueprint from the project browser into the hierarchy to link it.
Drop a component into a free collection template slot to reuse it for
logical rows. Drop a Tooltip blueprint onto a control to attach it. The
designer checks the saved dependency graph and reports the chain when a
link would create a cycle.

### Text shadows and animation

Select a Label and expand **Text Shadow**. Choose the RGBA **Shadow Color**
and adjust both components of **Shadow Offset** in logical pixels. Alpha
zero disables the shadow. Negative offsets move it left or up. The canvas
updates immediately and the text retains its existing layout measurements.
The reset arrows restore transparent color and a zero offset or inherited
values.

Add an AnimatedImage from the Graphics category. It starts with an empty
`default` animation. In **Animation**, set the initial animation, Autoplay
and Speed. Open **Edit Animations** to create, rename, duplicate or delete
named clips, select a source image and author the frame sequence.

**Existing slices** lists image regions from the current blueprint's enum
contract and shared `.blitdefs` enums. **Grid slicing** overlays selectable
cells on the source. Set cell width and height, X/Y offset and X/Y spacing.
Only complete cells are offered. Click a slice or cell, use Ctrl-click to
toggle or Shift-click for a range, or use Select all and Clear. Add the
selected frames at the end of the sequence. You can repeat this with other
source images.

In the horizontal frame strip, Ctrl-click toggles selection and Shift-click
selects a range. Drag selected frames to reorder them together. Ctrl+D
copies frame references, Delete removes them, and the context menu offers
duplication, removal and duration editing. Set the FPS and Loop for each
clip. Apply a duration in milliseconds to selected frames; zero restores
FPS timing. Use Play, Pause, Stop, Restart or the scrub slider to inspect
playback at the configured speed. Preview advancement leaves the draft
clean. Sequence edits apply immediately to the draft and canvas and can be
undone or redone. Save the blueprint to publish its changes to disk.
Renaming a selected initial animation updates its name; deleting one uses
`default` or the first remaining animation. Image paths and selected regions
are saved with each frame and participate in resource repair and publishing.

### Public component properties

Use **Properties** in the toolbar to define a blueprint's public data. Each
property has a name, a type, a default, an optional description, and an Array
modifier. Choose Enums or Dictionaries to define local reusable schemas and
Signals to define the component's public events. Open a record to edit its
details. The same ordered editor handles properties, enum members, dictionary
fields, signal parameters and array values. Drag its six-dot handle to an
insertion gap, or use the movement buttons. Back returns to the enclosing
record. Apply commits the draft as one undo step.

The supported types are String, Number, Bool, Color, Vec2, Rect, Enum, Dict,
Image, Image Slice and Resource. An enum member can have an optional image
and pixel region selected in the existing atlas editor. Dictionary values use
their schema fields, including nested dictionaries and arrays. An array can
contain zero or more values of its element type.

Shared enum and dictionary definitions live in versioned `.blitdefs` project
resources. Create a file with **File → New shared definitions…**, then use
**Definitions** or the Resources dock to reopen it. Import the resource on a
blueprint's Shared tab and select its schemas by name. The asset catalogue
identifies these resources and their dependents. Saving shared definitions in
the Designer rebuilds their dependent blueprints. After external edits, use
the workspace rebuild command.

Select a linked instance to see its public properties along with its
root layout and styling overrides. Each instance starts from the source
defaults. Edited values are highlighted, and the reset button removes the
override so future source-default changes flow through. Use the link button
beside a compatible control or linked-instance property to choose a public
property or nested field. For an array element, choose its index in the
binding picker. The picker shows compatibility and explicit number-to-text
and enum-to-image conversions. A bound field shows its source reference and
can be unbound with the same picker.

An internal named control's signal can forward to a typed public component
signal. Choose the control and event on the signal details page, then bind
the public parameters to compatible component data. Connect the public signal
from Blit code. Data updates are one-way, from the component's public
properties to its bound controls and linked child components. In Blit, use
`component.properties.name` to read or assign a declared property. The language
server completes names and schema fields from the saved contract. Assign an
authored enum member with `component.properties.kind = component.enums.Fruit.RED`.
This works for local and shared enum definitions, and bound images update using
the selected member's associated slice. Dynamic names remain available through
`ui.get_property`, `ui.set_property` and `ui.enum_value`.

Copy, paste, duplicate and remove can act on several selected subtrees. If
you select a parent and its descendants, the descendants are included with
the parent. **Paste as children** adds the copied subtrees to the inspected
container in hierarchy order. **Duplicate selected nodes** places copies
immediately after their originals. Each paste or duplication is one undo
step and selects the new nodes. Copied node names receive a unique numeric
suffix when they collide within the destination scope. Anonymous nodes remain
anonymous. The hierarchy and Inspector flag name conflicts, including inherited
linked component names. Each linked component and row template retains its
internal named-node scope. New subtrees start with empty exposed reference
names. The clipboard is shared between blueprints in the same
project folder. Saved links and links in unsaved open drafts both prevent a
component from being moved to trash. Confirming **Move blueprint to trash**
places the original file in `.blitui/trash` inside the project.

Choose **Edit → Add tooltip** to add editable hover content to the selected
control. Choose **Edit → Add row template** on a ListView, GridView, or TreeView
to add an embedded template with a caption. Both attachments appear below
their owner in the hierarchy. Edit their children and save them with the
blueprint. Use interactive preview to test hover behavior.

**Save** validates the authoring tree before replacing its file. A draft
with unresolved resource references can be saved with a warning so you can
repair it later. A strict check still fails until the missing resources are
repaired. Invalid authoring data that cannot be saved leaves the draft,
selection and history available.
**Save blueprint as** uses a native Save dialog, then validates the project
destination. It does not overwrite an existing blueprint. A successful save
rebuilds saved dependent blueprints. Use Ctrl+S to save or Ctrl+Shift+S to
save as (Command instead of Ctrl on macOS).
**Save blueprint as** also rebuilds dependents when the copy restores a
missing component. Use **File → Rebuild linked blueprints** to refresh the
whole workspace after external edits. BlitUI validates all changed outputs
before replacing any rebuilt file. A validation error identifies the
dependent blueprint and keeps the existing files and drafts available.
**View → Refresh project assets**
rescans the resources and reloads externally changed clean blueprint tabs.
Selections in Blueprints and Resources follow their project-relative paths
through a rescan. Removing an asset clears its selection and cancels its drag.
Rebuilding also reloads clean tabs for edited components whose compiled
files needed no rebuild. When a clean tab reloads, undo and redo start from
the new content. Unsaved drafts keep their edits and history. If the draft's
saved file changed externally, BlitUI reports the conflict and guards the
next save against that change.

The preview uses the same retained runtime as the game. Preview width and
height set its logical resolution. The selection outline is drawn separately
from the blueprint. The design viewport shows a window or popup blueprint
as an open sample, and a standalone tooltip is attached to a preview anchor.
**Run preview** or F6 opens a separate interactive instance at the
selected resolution in its own window. Close that window or use **Stop
preview** in the editor without closing the blueprint or losing edits. F6 or
Escape can also close the preview when its controls have finished handling
the key. Interactive preview runs built-in control
behavior using the document's data. App-specific signals and game code
remain in your Blit source.

The Tidelight Survey example in `examples/tidelight` includes a designer
project with a game HUD, reusable quest and pickup blueprints, and an
atlas-backed theme. Run `blitui` from that directory.
Open `assets/ui/hud.ui` or a component from the project browser.

The designer's launch chooser and viewport toolbar are themselves
blueprints. Open `tools/blitui/blit.project` from the Blit source
tree to edit those assets or their atlas-backed interface theme.

## Work in the design viewport

The editor layout follows the window size. **Run preview** opens its own
window using the authored preview resolution.

Scroll over the viewport to zoom around the pointer. Use the middle mouse
button to pan, or enable **Pan** and drag with the primary button. **Fit**
centers the preview. Each blueprint keeps its own resolution, zoom, pan,
grid visibility and spacing, grid and pixel snapping, and alignment and layout
guides. Switching tabs or reopening a saved blueprint restores its view.
Grid, canvas and selection outlines, layout and alignment guides, and
resize handles keep their screen-pixel thickness and size as the preview
zooms. The grid shows evenly spaced multiples of its configured increment
when individual cells would be too close to remain distinct.

Click a rendered control to select it. Drag from anywhere inside a freely
positioned control to move it; resize handles take priority. Flow containers
still position their own children. Hold Shift to toggle controls in
the selection, or Alt-drag to select controls fully inside a rectangle.
Dragging a selected member moves the freely positioned, unlocked members
together and creates one undo step. Selecting a node in an inactive tab or collapsed fold in the
Hierarchy reveals it on the design canvas. Selecting outside that branch
restores the authored page or fold state. Interactive preview starts with
the authored state. Select an attached tooltip, nested window, or one of its
children in the Hierarchy to display the overlay in the design viewport.
You can click the sampled content on the canvas to select it. Selecting a row
template or one of its children shows the materialized row. Click a control
in a different row to move the guides to that item while editing the same
template. An empty collection shows a temporary sample while its template
is selected. Saved blueprints and **Run preview** use the authored items.
Resize a selected local control with the handles on its
outline. The parent layout still places the control and applies its size
limits. A handle edits the corresponding dimension and the corner edits
both. Press Escape or switch window focus to cancel an in-progress move or
resize. The authored layout and edit history are preserved. Use the preview
resolution fields for the root viewport.

The grid visibility and grid snap tools are independent. The viewport
options button opens grid spacing and optional pixel snapping. The
alignment tool draws one line for each edge or center shared with the parent
content or a visible sibling. **Layout** shows the selected control's
padding, margins, and applicable anchor. These guides
stay in the design viewport. A blueprint without saved preferences starts
with the project defaults. **View → Save preview defaults** explicitly updates
the defaults for future documents; ordinary viewport changes never write to
`blit.project` or mark the blueprint as modified.

The lock tool keeps a node from being picked or transformed on the canvas.
The group tool makes a descendant click select the grouped ancestor. Both
leave hierarchy editing available. BlitUI stores these marks, expanded
hierarchy branches and the viewport settings in the project's existing
`.blitui/blit.project.canvas.json` file (legacy workspaces use their own
manifest name). These settings are editor-only and are not published. Save
structural edits to keep the corresponding marks across sessions; recovery
drafts also retain their editor state. **Save blueprint as** copies the current
state to the new file, and moving a blueprint to project trash removes its
metadata. External replacements and renames start with project defaults rather
than inheriting another file's settings. Missing entries are pruned on the next
metadata save.

## Missing project resources

BlitUI groups unresolved project-relative references by asset in **Missing
Project Resources**. The list distinguishes missing files from invalid files
and incompatible image regions or patches. **Continue Editing** dismisses the
notification without changing any references. Reopen it from **View → Missing
Project Resources** or the warning in the status bar.

The editor canvas shows a red X for an unresolved texture; other texture-button
states keep their own images. Missing fonts use the editor fallback, and a
missing theme uses default styling. A theme that opens but has broken skins or
fonts keeps its other rules. An unavailable linked component remains in the
hierarchy and uses the containing blueprint's saved component layout when
available. The authoring placeholders never replace the stored references.

Choose **Locate** from the warning list or the affected inspector field to
open the native file picker. Choose **This Reference** to update the specified
owner and field, or **All References** to stage all matching references in the
reported documents. Replacements preserve atlas regions and patch settings. If
the new image is too small, use **Edit Region** or **Region & patch** to correct
the existing reference. External images and fonts require an explicit copy into
the project. Relinking works on drafts, including open unsaved drafts; use each
document's Undo/Redo and save explicitly. If the replacement affects multiple
themes, repair and save them one at a time in the theme editor.

BlitUI checks known dependencies while running. Returning a file to its
original location restores the preview automatically; **Refresh project assets**
also rescans configured locations and checks replacements on demand. BlitUI does
not guess a new path. You can save structurally valid incomplete drafts, but a
runtime Preview or `blitui check` must pass strict validation. Publishing a
`blit.project` also rejects unresolved required UI dependencies. A file that
cannot be structurally decoded must be restored or replaced, not overwritten
with a recovery draft.

## Recover drafts

If a blueprint was saved under an old nested workspace, open it from the
game-root project and choose **Edit → Repair resource paths**. The command
changes only missing references with a unique match for the complete old path
under an ancestor of the file. It preserves existing paths, atlas coordinates,
patch settings, and component links. It does not write files: review the
preview and save explicitly. Use **Repair resource paths** in the theme editor
for a linked theme, and repair linked components in their own tabs before
repairing the blueprint that uses them. Ambiguous or missing matches are
reported instead of guessed.

The designer checkpoints applied blueprint and theme edits about once per
second. It offers recovery when you reopen a project with drafts. Choose
**File → Recover drafts…** to return to the list after closing it.

**Restore draft** opens the edits for review. Save explicitly to update the
asset. If the original changed since the draft was recorded, choose a new
path in the recovery window. To keep a copy of a blueprint you are editing,
use **File → Save blueprint as…**. For a theme, enter a new path and choose
**Save theme**.

**Keep drafts and quit** writes pending drafts before closing the editor.
Drafts live under `.blitui/recovery` in the project folder and are excluded
from game packages. Saving or discarding an edit clears its recovery draft.

## Edit a theme

Choose **File → New theme** or **File → Open theme** for a native dialog.
You can also select a theme in the resource browser and choose
**File → Edit selected theme**. Add a rule for all controls or for a
`ui.set_variation` in code. On a smaller window, the rules, properties, and
preview panes scroll independently of the top action row.
variation with a blueprint node's `variation` property or with
`ui.set_variation` in code.

Use **Style & Palette** to edit layout, typography, and shared colors.
Use **Component paints** to edit paints for individual parts and states.
The state list follows the selected control and part. An older paint for
an unused state remains editable and is marked **unused**.
The preview shows the selected kind with example content and displays its
overlay when applicable. Choose **Test controls** to try focus, hover, and
activation in the retained sample. F6 returns to the theme editor.
**Save theme** writes the binary asset and refreshes the blueprint preview.
**Save as** opens a native dialog to choose another `.uitheme` destination.
Theme edits have their own Undo and Redo history.

Use **Region & patch…** on a theme paint or **Edit Region…** in the blueprint
inspector. The canvas has its own toolbar; the inspector on the right
scrolls without moving **Cancel** or **Use selection**. Drag the window's
lower-right grip to resize it, or use **Maximize** and **Restore**. Drag the
split divider to change the canvas and inspector widths.

Drag across the source to select a region, drag inside a smaller selection
to move it, or drag its handles to resize it. Shift-drag starts a new
selection. The wheel zooms over the canvas and scrolls over the inspector.
Middle drag or the pan tool moves the texture; **Fit** resets the view.
In **Selection Grid**, configure cell size, offset and spacing. **Show grid**
and **Grid snap** are independent. Region **Reset** restores the selection
that was present when the editor opened.
When ninepatch is enabled, drag the gold guides to move the borders. The
numeric fields accept exact coordinates and border widths. An ordinary Image
slice hides the patch settings. Adjust **Preview
size** to see how the selected mode, edges, and center render at different
dimensions. The checkerboard marks transparent areas.

## Package the designer from source

The application source is in `tools/blitui`. To run it with a Blit compiler
from the same checkout, run `blit tools/blitui/main.bl -- PROJECT`.
SDK assembly invokes the existing publishing system to create the
standalone executable.

```sh
python tools/package_blitui.py --sdk /path/to/staged-sdk --target linux-x64
```

Choose the target that matches the staged SDK. The packaging tool uses the
bundled target runtime or the matching staged qualified target. Pass
`--runtime` when the redistributable target is stored in a separate
directory. Add the resulting SDK's `bin` directory to PATH to run
`blitui` from any project.

From the Blit source checkout, run
`python -B tests/blitui_sdk.py /path/to/extracted-sdk` to verify the installed
launcher and workspace workflows. Use `--headless` to check the launcher and
game archive on a machine without a graphics device.
