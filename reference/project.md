# Project manifests

`blit.project` is ordinary JSON. Its directory owns the paths used by the
publisher, source runtime and BlitUI. Publishing settings remain at the top
level; the optional `ui` object only controls authoring. An empty object is
a valid manifest. `blit new DIRECTORY` and `blit init [DIRECTORY]` generate it.

```json
{
  "name": "DigGame",
  "id": "com.example.diggame",
  "version": "1.2.0",
  "entry": "main.bl",
  "assets": {"include": ["assets/**"], "exclude": ["**/*.psd"]},
  "package": {"embedded": true, "compression": true},
  "targets": {"demo": {"target": "linux-x64", "tags": ["demo"]}},
  "ui": {
    "components": ["assets/ui/components"],
    "preview": {"width": 960, "height": 540, "scale": 1},
    "snap": {"enabled": true, "grid": 8, "alignment": true}
  }
}
```

## Discovery and resource paths

- Run `blitui` in your project's integrated terminal. The closest
  `blit.project` in the working directory or its ancestors opens without the
  chooser. Outside a project the chooser opens, including recent projects.
- `blitui /path/to/blit.project` opens an exact file. `blitui assets/ui/screen.ui`
  searches upward from the blueprint's directory. An invalid nearest manifest
  is reported; it is not ignored in favor of an ancestor.
- Run `blit build` from the project or a descendant. Use
  `blit build --project /path/to/blit.project --profile demo` to select a
  manifest explicitly. An explicit directory selects that directory, not an
  ancestor. An explicit entry remains relative to the shell's directory.
- `blit FILE.bl` discovers a canonical root from the source file's directory.
  `--root DIRECTORY` overrides that choice. Standalone scripts work without
  configuration; check-only compilation does not read manifests (use `--root`
  to check a nested script with project-root imports).

Tidelight Survey's blueprint at `assets/ui/hud.ui` references
`assets/art/plates.png` from its project directory. Load it from
`examples/tidelight` or use the same paths in your own game.

```blit
import ui

hud := ui.load("assets/ui/hud.ui")
free(hud)
```

The preview uses the same paths. Selected blueprints and
themes bring their required runtime images, fonts and themes into the pack
under the existing [publishing rules](publishing.md). The source manifest is
not a runtime asset.

## Settings

Root publishing properties are optional:

| Setting | Meaning and default |
| --- | --- |
| `name`, `id`, `version` | Display name (directory name), stable lowercase dotted ID (derived from name), and semantic version (`1.0.0`). |
| `author`, `description`, `icon` | Optional distribution metadata and a project-relative icon file. |
| `entry`, `output`, `mode`, `scripts` | Entry script (`main.bl`), output root (`build`), `release` or `debug`, and additional scene `.bl` paths (none). |
| `assets.include`, `assets.exclude` | Publishing glob arrays. Omitting includes uses existing automatic selection; `[]` explicitly selects none. Excludes take precedence. |
| `package.embedded`, `package.compression`, `package.encryption` | Embed assets (`true`), compress assets (`true`), opt into encrypted packages (`false`). |
| `targets` | A distinct list of platforms, or an object of named profiles. A profile requires `target` and accepts `tags`, `entry`, `mode`, `scripts`, `assets` and `package`. Omitted settings inherit root values. Defaults to the host platform when no targets or profiles are selected. |
| `targets.<profile>.memory` | Browser profiles can select a linear-memory growth ceiling with `low`, `normal` (default), `high` or `maximum`. See the [browser publishing limits](publishing.md#browser). |
| `windows.console`, `macos.category` | Use the Windows console player (`false`); macOS application category (`games`). |
| `$schema` | Optional JSON editor metadata. Blit never downloads it. |

The supported targets are `linux-x64`, `linux-arm64`, `windows-x64`,
`windows-arm64`, `macos-universal`, `web-wasm32`, and `web-wasm64`. Tags can gate behavior with
`system.has_feature`. See [Publishing](publishing.md) for metadata, profiles,
backend selection, file dependencies and platform-specific requirements.
`xpack.json` remains the separate format for expansion packs.

The `ui` settings are independent of publishing globs:

| Setting | Meaning and default |
| --- | --- |
| `ui.assets` | General discovery locations; defaults to the project directory (`["."]`). Scans skip hidden entries and filesystem links. |
| `ui.blueprints`, `ui.themes` | Additional discovery locations; files and directories are allowed. |
| `ui.components` | Locations whose `.ui` files appear as components. When omitted, discovered `.ui` files under directories named `components` are classified as components. |
| `ui.resources` | Named associations to project-relative resources. |
| `ui.preview` | `width` and `height` from 1 to 65536, `scale` from 0.01 to 64. Supply all three when set; defaults to 960 × 540 at 100%. |
| `ui.snap` | `enabled`, `grid` (1–65536), and `alignment`. Supply all three when set; defaults to off, 8 and on, respectively. |
| `ui.editor` | Shared `layout_guides`, `show_grid`, `pixel_snap` defaults. Show Grid follows snapping unless set explicitly. Unknown legacy preference data is preserved. |

**Save preview defaults** only updates the authoring section. Recent projects,
open documents and recovery drafts are not stored in the manifest.

## Compatibility and migration

Automatic discovery prefers `blit.project` to legacy files and never merges
them on load. Without a canonical manifest, publishing still supports
`publish.json` in the working or explicit entry directory, and BlitUI still
supports version 1 `.uiproject` workspaces. An explicitly named legacy file
can be opened for compatibility; in BlitUI, the legacy game-root safeguard
still applies. If a folder contains several legacy UI manifests and no
canonical manifest, specify the one to open.

For an existing game, run the following from the directory containing
`publish.json` and `game.uiproject`:

```sh
blit migrate game.uiproject
blitui blit.project
blit build
```

Or use `blit migrate` when there is only one legacy workspace. The command
keeps all publishing values and moves the workspace's discovery, preview,
snapping and editor settings into `ui`; it removes only the duplicate legacy
identity and format version from the new representation. It does not move
assets, change resource paths, overwrite an existing `blit.project` or delete
either input file. Keep the legacy UI file until any drafts created under it
have been recovered. When there is only a publisher or only a UI manifest,
the same command migrates that file. If legacy names or IDs disagree with the
existing publishing identity (including default values), reconcile them
explicitly before retrying. For old UI-only IDs that are not valid publishing
IDs, choose a dotted ID explicitly. Run migration at the original resource
root; for a workspace rooted elsewhere, reconcile the roots and referenced
paths before combining them.

## JSON Schema and editors

The authoritative schema is [`schemas/blit.project.schema.json`](../schemas/blit.project.schema.json),
also installed under `share/blit/schemas`. The Blit extension associates the
exact filename with built-in JSON support in VS Code and VSCodium. It bundles
the matching schema for offline completion, enum suggestions, descriptions
and validation; you don't need a `$schema` property.

New manifests from `blit new` and `blit init` include a `$schema` URI.
Release SDKs link to the matching tag, and development builds link to a fixed
commit containing the same schema. Existing manifests can keep using the
schema bundled with the extension or a local SDK copy.
