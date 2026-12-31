# Project manifests

`blit.project` is ordinary JSON. Its directory owns the source and resource
paths for the runtime and publisher. An empty object is a valid manifest.
`blit new DIRECTORY` and `blit init [DIRECTORY]` generate it.
Their starter settings put automatically discovered assets in a separate,
compressed, unencrypted `.blpk`. Keep it beside the launcher. Initialization
preserves an existing manifest. For a legacy `publish.json`, use `blit migrate`
to keep its settings.

```json
{
  "name": "DigGame",
  "id": "com.example.diggame",
  "version": "1.2.0",
  "entry": "main.bl",
  "assets": {"include": ["assets/**"], "exclude": ["**/*.psd"]},
  "package": {"embedded": false, "compression": true, "encryption": false},
  "targets": {"demo": {"target": "linux-x64", "tags": ["demo"]}}
}
```

## Discovery and resource paths

- Run `blit build` from the project or a descendant. Use
  `blit build --project /path/to/blit.project --profile demo` to select a
  manifest explicitly. An explicit directory selects that directory, not an
  ancestor. An explicit entry remains relative to the shell's directory.
- `blit FILE.bl` discovers a canonical root from the source file's directory.
  `--root DIRECTORY` overrides that choice. Standalone scripts work without
  configuration; check-only compilation does not read manifests (use `--root`
  to check a nested script with project-root imports).

Choose the demo profile from a project subdirectory, or select the manifest
explicitly from any working directory.

```sh
blit build --profile demo
blit build --project /path/to/blit.project --profile demo
```

Package resources with project-relative paths. Texture font definitions use
PNG paths relative to their descriptor. The publisher includes required sheets
for every selected texture font. See the [publishing rules](publishing.md).

## Settings

The table shows the defaults for omitted properties. The starter explicitly
sets `package.embedded` to `false`.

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

## Compatibility and migration

Publishing prefers `blit.project` and can still read a standalone
`publish.json` in the working or explicit entry directory. Run `blit migrate`
from the project directory, or pass the directory as an argument. The command
copies the publishing settings into a new `blit.project` and preserves the
original `publish.json`.

```sh
blit migrate
blit build
```

## JSON Schema and editors

The authoritative schema is [`schemas/blit.project.schema.json`](../schemas/blit.project.schema.json),
also installed under `share/blit/schemas`. The Blit extension associates the
exact filename with built-in JSON support in VS Code and VSCodium. It bundles
the matching schema for offline completion, enum suggestions, descriptions
and validation; you don't need a `$schema` property.

New manifests from `blit new` and `blit init` reference the
[live project schema](https://raw.githubusercontent.com/Shmellyorc/Blit/main/schemas/blit.project.schema.json).
Blit preserves existing manifests and custom schema references. For offline
editing, omit `$schema` to use the extension's bundled copy, or associate
`blit.project` with `share/blit/schemas/blit.project.schema.json` in your SDK.
