# Binary UI blueprint format

A `.ui` file describes one retained control tree. It can represent a menu, a HUD or a reusable component. It stores values, resource paths and direct reference indices. Code and event handlers belong in Blit source. Saves use version 2, version 3 for component contracts, or version 4 for AnimatedImage. The loader also reads older versions.

Run `blitui check assets/ui/hud.ui` from the project root to validate a saved blueprint and its nested dependencies without opening the editor. Use `--root PROJECT` to select another project directory. The blueprint path is relative to that directory. Windows also accepts backslashes. A failed check exits with a diagnostic that identifies the affected file or dependency chain.

BlitUI validates the draft before replacing a blueprint and keeps the draft open when validation fails. The compiler treats `ui.load` as an ordinary native call. At runtime Blit reads the flattened tree and resolves its media and reference indices. Publishing reads the resource table to package required assets.

## Editable trees

Use `ui.read_blueprint` and `ui.save_blueprint` to edit a tree. Use
`ui.preview_blueprint` to instantiate a draft in memory through the runtime
loader. The optional `root` is the local project directory for the blueprint
and its resource paths.

A control record contains `control` and can contain `properties`, a `children`
array, a `tooltip` and an `item_template`. Use `properties.name` to name a
control for code access through `nodes`. A linked record contains a
project-relative `component` path and can set `properties.name` for the
instance root. A save flattens each link and retains the source paths and
boundaries of its nested components. Records can include `refs` to retain
legacy explicit aliases.

Property names and types come from `ui.control_info`. An image is a path or a
record with `path` and `region`. A patch record holds `image` and a native
ninepatch `value`. Font and theme properties use asset paths. Logical items
use `id`, `text` and optional `disabled`, `expanded` and `parent` fields.
Identify a tree item's parent by ID. A parent can appear anywhere in the list.

A Label may use `text_runs` in place of `text`. Each run is a string or a
record with string `text` and a native `color`. Plain strings and omitted
or nil colors inherit the current text color. The limit is 4,096 runs
and 65,536 UTF-8 bytes in their concatenated text.

An AnimatedImage accepts `animations` as an array of named records with
`name`, `fps`, `loop` and `frames`. Each frame contains `image` (path or
path/region record), optional `slice` (authoring label), and optional positive
`duration` in seconds. An empty frame array is valid. `animation` selects
the initial clip; `autoplay` defaults to true and `speed` to 1. The image
resource table deduplicates frame references and includes them in publishing.
Label `shadow_color` and `shadow_offset` use their normal color and vector
encodings, with transparent and `vec2(1, 1)` defaults. Explicit offsets,
including `vec2(0, 0)`, are stored and preserved. The `layer` property is a
signed 32-bit integer with default zero; negative and positive values use
the existing signed scalar encoding.

The `theme` property names a binary `.uitheme` asset. The prepared blueprint
retains the loaded theme and its media. Set `variation` on a node to use its
named theme rules. Publishing includes theme assets and their referenced
images and fonts, including dependencies outside the include patterns.

## File structure

The 20-byte header starts with the eight bytes `42 4c 49 54 55 49 00 00`. The next fields are the little-endian version (u16), flags (u16, currently zero), body length (u32) and CRC-32 of the body (u32, IEEE). The file ends at the declared body length. Fixed-width fields are little-endian. Variable unsigned integers use canonical unsigned LEB128, limited to 32 bits. Floating-point fields use finite IEEE 754 binary64. Indices are zero-based except for optional parent indices. The file can be compressed by the game asset pack.

The body contains these tables in order.

| Table | Records |
| --- | --- |
| Strings | Count followed by byte length and the UTF-8 bytes for each string, ordered by unsigned byte comparison and deduplicated. |
| Resources | Count followed by kind byte (image 0, font 1, theme 2), project-relative path string index and region flag. An image region uses four binary64 fields for x, y, width and height. |
| Ninepatches | Count followed by image resource index, four u16 source fields, four u16 border fields and one byte each for mode, edge fill and center fill. |
| Nodes and properties | Node count and total property count followed by the nodes in depth-first order. A node contains its control ID, relationship byte, encoded parent and property count. Its properties follow in ascending property ID order. |
| Exposed references | Count followed by scope root index, a flag byte, name string index and target node index, sorted by scope and name. The flag byte is 1 for an inherited reference from a linked asset and 0 for a local reference. Version 1 records contain just the name and target indices and implicitly use the root scope. |
| Nested components | Count followed by flattened component root index and source `.ui` path string index, sorted by root index. This table preserves the authoring relationship. The flattened nodes and properties contain the corresponding runtime data. |

Counts, string lengths, IDs and indices use unsigned LEB128 unless a fixed width is listed. The optional parent field stores zero for no parent and the parent index plus one otherwise. Relationship codes are child 0, tooltip 1 and collection item template 2. Reference names are unique Blit identifiers of up to 128 bytes within their scope. A reference targets a node within its scope and within the same item-template instance.

The loader builds the named-node index from the stored `name` properties.
Component roots and item-template roots bound that index. A named linked
instance is visible in its containing scope. Its descendants are visible
through that instance's own `nodes` view. Repeated names inside one scope
produce a diagnostic when code looks up that name. The legacy reference
table continues to serve `.refs` lookups in each supported file version.

Each node property stores its registry ID followed by the value in the registry's type. Strings, resources and ninepatches use indices into their tables. Booleans occupy one byte, integers and RGBA colors use four bytes, and enums use their unsigned ordinal. Vectors and rectangles contain two and four binary64 components. Choice lists contain a count followed by string indices. An item list contains a count followed by nonnegative signed 64-bit IDs, caption indices, encoded parent indices and a state byte whose low bits hold disabled and expanded. Captions are limited to 4,096 bytes. Version 1 TreeView items require parents to appear first. Version 2 allows forward parent indices and rejects cycles.

Preparation builds a collection's item index and initial tree structure once.
Instances share the authored caption strings and keep their own item order,
selection, and expanded branches. Changing a caption with `ui.set_item`
updates that instance. Live collections retain their caption storage after
the prepared blueprint handle is freed.
ListView, GridView and TreeView accept a `virtualized` boolean in their
properties. Existing assets default to `true`. With a row template and
`virtualized = false`, each logical item gets a retained hierarchy. The
runtime still clips its paint to the visible viewport and skips collapsed
tree rows.

The version 2 Label text run property stores a count followed by a string
index and color flag for each run. Flag zero inherits the current text
color. Flag one is followed by the four-byte color. The runtime joins
the text and calculates its color transitions during preparation.

Version 4 animation records store a clip count, then a name string index,
FPS binary64, loop byte and frame count per clip. Each frame stores an image
resource index, optional slice label string index plus one (zero for absent)
and binary64 duration (zero for FPS timing). The reader validates unique
names, complete resource indices and finite positive timing values. Prepared
instances share the resolved frame definitions.

During authoring the codec checks property values, child policies, scoped names and component records. The runtime reader checks the binary envelope, storage limits, record types and indices, and uses the depth-first node order to obtain subtree bounds in the same pass. It enforces the runtime tree depth limit, a 65,536-node limit and a 32 MiB file limit. Asset paths use forward slashes and project-relative components.

## Designer workspace

The optional `ui` section of [`blit.project`](project.md) configures authoring
discovery. Project identity comes from the manifest's top-level `name` and
`id`. For example:

```json
{
  "name": "Sensor Station",
  "id": "station.sensors",
  "ui": {
    "assets": ["assets"],
    "blueprints": ["assets/ui"],
    "components": ["assets/ui/components"],
    "themes": ["assets/ui/themes"],
    "resources": {"interface_font": "assets/fonts/interface.ttf"},
    "preview": {"width": 1280, "height": 720, "scale": 1},
    "snap": {"enabled": true, "grid": 8, "alignment": true},
    "editor": {"show_grid": true}
  }
}
```

Each location array accepts individual files and directories. Discovery
scans directories recursively, deduplicates overlapping locations and skips
hidden entries and filesystem links. Omitting `assets` scans the project
directory. Use an explicit list to limit discovery in a larger project.
All paths in the manifest are project-relative. A recognized blueprint in
`components` is listed as a reusable component. The index includes each
blueprint's direct component paths and flattened runtime resource paths.
Catalog issues identify unreadable blueprints and unresolved locations and
resources. Set the path of a moved resource in the manifest association or
blueprint that references it.

After saving a changed blueprint, pass its path to `ui.rebuild_project`.
Omit that path to refresh all linked blueprints, including after a tool
outside BlitUI edits several components. BlitUI exposes the same operation
under **File → Rebuild linked blueprints**.
The rebuild checks component links and stages every changed dependent before
replacing files. BlitUI passes `validate = true` to check runtime construction
of each changed output before any replacement. The rebuild uses new component
snapshots throughout the dependency chain and skips files whose bytes are
unchanged. Replacements take place
one file at a time. If an operating-system error interrupts replacement,
rerun the rebuild with the same changed path or rebuild the whole workspace.
A compilation or validation error during staging leaves the existing
dependents intact.

Games load the compiled `.ui` assets directly. Publishing omits source project
manifests and includes the runtime resources from selected
blueprints independently of designer discovery settings.
