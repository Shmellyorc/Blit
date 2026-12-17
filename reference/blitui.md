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
```

Relative launch paths start from your working directory. Opening a blueprint
finds the nearest project manifest above that file and opens the matching
document. Use **File → Create project** to write a manifest for an existing
folder. Use **File → New blueprint** to create a document in that project.
The asset and blueprint browsers discover the files covered by the project's
manifest.

Open multiple blueprints in document tabs. Select a row in **Hierarchy**
to inspect the control and its exposed names. Select a property, edit the
value, and choose **Apply**. **Reset** removes its authored override. Choose a
resource from the browser or use **Browse** with a selected image, font, or
theme property. The part of the document associated with a linked component
is edited in that component's own tab.

Use **Add** to insert a retained control or a linked component. Drag a child
row above, below or inside another hierarchy row to reorder or reparent it.
You can copy, paste, duplicate, remove and undo edits. Pasting and
duplicating clear reference names on the new subtree so its names can be set
independently. A blueprint in use by another discovered blueprint cannot be
moved to trash. Confirming **Move blueprint to trash** places the original
file in `.blitui/trash` inside the project.

**Save** writes the current document and rebuilds saved dependent blueprints.
The preview uses the same retained runtime as the game. Preview width and
height set its logical resolution. The selection outline is drawn separately
from the blueprint. **Run preview** or F6 opens the interactive view at the
selected resolution. F6 or Escape returns to the editor when the controls
have finished handling the key. Interactive preview runs built-in control
behavior using the document's data. App-specific signals and game code
remain in your Blit source.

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
