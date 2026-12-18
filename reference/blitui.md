# Blit UI Designer

Launch `blitui` to choose an existing project or create a UI project in a
local folder. You can also pass a directory, a `.uiproject` manifest or a
`.ui` blueprint.

```sh
blitui
blitui .
blitui /path/to/project
blitui station.uiproject
blitui assets/ui/hangar.ui
blitui check assets/ui/hangar.ui
```

Relative launch paths start from your working directory. Opening a blueprint
finds the nearest project manifest above that file and opens the matching
document. Use **File → Create project** to write a manifest for an existing
folder. Use **File → New blueprint** to open an empty draft in that project.
Use **Add** to choose its first control or linked component, then save the
blueprint. Deleting the root clears the draft and can be undone.
The asset and blueprint browsers discover the files covered by the project's
manifest.

Use `blitui check FILE.ui [--root PROJECT]` for a read-only validation of a
saved blueprint without a window. This reports a failing dependency chain
or any runtime construction error. Use a blueprint path relative to the
current directory or the directory passed as `--root`.

The blueprint and resource browsers, hierarchy, and property inspector show
a scrollbar when their contents overflow. Drag the thumb or use its step
buttons. Wheel scrolling and keyboard selection update the thumb position.

Open multiple blueprints in document tabs. Select a row in **Hierarchy**
to inspect the control and its exposed names. Select a property, edit the
value, and choose **Apply**. **Reset** removes its authored override. Choose a
resource from the browser or use **Browse** with a selected image, font, or
theme property. You can also drag a resource onto a compatible property row
in the inspector. Drop an image onto a ninepatch property to open the shared
region and patch editor. Edit a linked component in its own tab.

Use the Label's **text_runs** property to color individual runs of text.
Select a run to edit its caption. Clear **Theme color** to choose a color
with the swatch. Use **Add**, **Remove**, **Up**, and **Down** to edit run
order, then choose **Apply** to update the preview. Applying **text_runs**
replaces **text**. Apply **text** to enter a plain caption again.

Use **Add** to insert a retained control or a linked component. Type in
**Search** on the **Controls** tab to filter names, then press Enter to insert
the selected match. Drag a child
row above, below or inside another hierarchy row to reorder or reparent it.
Drag a blueprint from the project browser into the hierarchy to link it.
Drop a component into a free collection template slot to reuse it for
logical rows. Drop a Tooltip blueprint onto a control to attach it. The
designer checks the saved dependency graph and reports the chain when a
link would create a cycle.

Copy, paste, duplicate and remove can act on several selected subtrees. If
you select a parent and its descendants, the descendants are included with
the parent. **Paste as children** adds the copied subtrees to the inspected
container in hierarchy order. **Duplicate selected nodes** places copies
immediately after their originals. Each paste or duplication is one undo
step and selects the new nodes. New subtrees start with empty exposed
reference names. The clipboard is shared between blueprints in the same
project folder. Saved links and links in unsaved open drafts both prevent a
component from being moved to trash. Confirming **Move blueprint to trash**
places the original file in `.blitui/trash` inside the project.

Choose **Edit → Add tooltip** to add editable hover content to the selected
control. Choose **Edit → Add row template** on a ListView, GridView, or TreeView
to add an embedded template with a caption. Both attachments appear below
their owner in the hierarchy. Edit their children and save them with the
blueprint. Use interactive preview to test hover behavior.

**Save** validates the current tree, references, linked components and
runtime resources before replacing its file. A failure reports the problem
in the status bar and preserves the unsaved tree, selection and history.
**Save blueprint as** uses the same validation and shows any error in its
dialog. A successful save rebuilds saved dependent blueprints.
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
selected resolution. F6 or Escape returns to the editor when the controls
have finished handling the key. Interactive preview runs built-in control
behavior using the document's data. App-specific signals and game code
remain in your Blit source.

The Tidelight Survey example in `examples/tidelight` includes a designer
project with a game HUD, reusable quest and pickup blueprints, and an
atlas-backed theme. Run `blitui tidelight.uiproject` from that directory.
Open `assets/ui/hud.ui` or a component from the project browser.

The designer's launch chooser and viewport toolbar are themselves
blueprints. Open `tools/blitui/designer.uiproject` from the Blit source
tree to edit those assets or their atlas-backed interface theme.

## Work in the design viewport

The editor layout follows the window size. **Run preview** fills the window
using the authored preview resolution.

Scroll over the viewport to zoom around the pointer. Use the middle mouse
button to pan, or enable **Pan** and drag with the primary button. **Fit**
centers the preview. Each open blueprint keeps its own view.

Click a rendered control to select it and hold Shift to toggle controls in
the selection. Selecting a node in an inactive tab or collapsed fold in the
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

**Grid** shows the grid and rounds resize dimensions to its spacing.
**Alignment** draws one line for each edge or center shared with the parent
content or a visible sibling. **Layout** shows the selected control's
padding, margins, and applicable anchor. These guides
stay in the design viewport. Choose **View → Save preview defaults** to
store the preview resolution, zoom, and guide preferences in the project.

## Recover drafts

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

Choose **File → New theme** or select a theme in the resource browser and
choose **File → Edit selected theme**. Add a rule for all controls or for a
specific control kind. A rule can also have a variation name. Select a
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
Theme edits have their own Undo and Redo history.

Use **Region & patch…** on a paint with an image or in the blueprint
inspector. Drag across the texture to select a region.
When ninepatch is enabled, drag the gold guides to move the borders. The
numeric fields accept exact coordinates and border widths. The preview shows
the patch using the selected mode and fill settings.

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
