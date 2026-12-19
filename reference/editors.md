# Editor integration

Use the Blit SDK binaries from the same build for the compiler, language server,
formatter, and debugger. Add the SDK's `bin` directory to the editor's `PATH`.
The editor integration sources are installed in `share/blit/editors`.

## VS Code and VSCodium

Download `blit-vscode.vsix` from the `blit-vscode-extension` artifact in the
editor extension workflow. The artifact also contains a SHA-256 manifest.

To build the extension yourself, use `share/blit/editors/vscode` in a writable
SDK staging directory. Node.js 22 or newer is required for packaging.

```sh
npm ci --ignore-scripts
npx --yes @vscode/vsce@3.7.1 package --allow-missing-repository --out blit.vsix
```

Use **Extensions: Install from VSIX** to install it in either editor. Open the
project folder before editing its `.bl` scripts. Set `blit.languageServer.path`
and `blit.debugger.path` in user settings when using full executable paths.
The extension also opens `blit.project` as JSON and supplies the bundled schema
for offline completion, hover help and validation. See [Project manifests](project.md).
With a Blit script open, **Debug current Blit script** starts the adapter. The
debug configuration supports `program`, `cwd`, `args`, `stopOnEntry`,
`virtualTime`, and `crashReport`.

While stopped, expand a scene or resource handle in **Variables** to inspect
its properties. Imported modules appear as scopes named for their aliases.
Scene callback frames show the instance ID in **Call Stack**.

**Blit: Profile Current Script** runs the open script as a task and writes the
profiler's JSON report to the selected destination. Set `blit.profiler.path`
when using a profiler outside `PATH`.

After a dot, the language server completes fields and methods from the
receiver's type. This includes native values such as `vec2` and `date`,
resource properties such as `timer.finished`, and chains such as
`hero.position.x`. Completion also follows declared function return
types and imported variables. UI signal availability depends on the
control. A direct constructor or a reference from a known local blueprint
provides that information. Use **Go to Definition** on an exposed reference
to see its exact declaration in the blueprint's read-only reference list.

## Asset paths and texture fonts

Inside a standard-library path argument, type an opening quote or a directory
separator to request local path completion. The language server lists the
current directory's files that match the API's formats and offers directories
for navigation. It preserves filename case and escapes characters for Blit
strings. This also works with module aliases, named arguments, and image or
sound path lists passed to `resource.preload`. A typed filename or computed
string can still be passed directly.

In VS Code and VSCodium, accept a directory with Tab, Enter, or the mouse to
keep the cursor inside the path string and immediately see the directory's
contents. Accepting a filename ends the completion. Other LSP clients can
enable the same behavior by setting `initializationOptions.assetPathCompletionCommand`
to the name of their suggestion command.

Most asset APIs resolve paths from the project root. UI authoring functions
use a statically known `root` for completion, navigation, and missing-file
warnings. The editor can resolve a string literal, a string declared with
`const`, or a literal string field read directly from an inline dictionary.
Workspace dictionaries returned by `ui.open_project` resolve at runtime.
Scene paths beginning with `/` are project-rooted. Calls that use the process
working directory, such as `ui.open_project`, use the language server's
working directory for completion. Archive member names and other paths
inside a runtime mount depend on the running program's resources.

Use **Go to Definition** on a literal file path to open the resolved local
asset. The language server reports a missing path when the API requires an
existing local file or directory and the path resolves statically. Paths
through the virtual filesystem may come from archives or XPacks, so an
absent local copy of one of those paths does not produce a warning.
A recognized write to the same destination also suppresses the warning,
including a blueprint save using a separate workspace root.

The `chars` argument of `font.create` and `font.from_image` suggests strings
such as `font.charset.ASCII` and `font.charset.RAYLIB`. Completion inserts
the qualified constant. Completion details and hover show the exact glyph
order and expected cell count, and signature help describes how to supply a
custom order.

## Vim

Add the SDK's `share/blit/editors/vim` directory to `runtimepath` in `.vimrc`.
It supplies file recognition, syntax, line comments and formatting through
`gq`. For navigation and compiler diagnostics on Vim 9, install
[yegappan/lsp](https://github.com/yegappan/lsp). Its ordinary `:LspGotoDefinition`,
`:LspHover`, `:LspRename` and diagnostic commands use `blitls` in Blit buffers.
Set `g:blit_lsp_path` or `g:blit_formatter_path` to use full SDK executable paths.

For debugging with [Vimspector](https://github.com/puremourning/vimspector),
copy the SDK's `share/blit/editors/vimspector/blit.json` into the project's
`.vimspector.json` or merge its adapter and configuration into that file.
Open the entry script and launch **Debug current Blit script**.

On Vim 9.2.0858, Vimspector revision `66bb71d` raises E495 in its upstream
`BufNew` handler when it opens an unnamed buffer. For that revision, pass
`bufname(str2nr(expand('<abuf>')))` to `vimspector#OnBufferCreated` in the
`BufNew` handler.

## Neovim

Add both the SDK's `share/blit/editors/vim` and `share/blit/editors/neovim`
directories to `runtimepath`. Call `require("blit").setup()` from `init.lua`.
It uses the built-in LSP client and selects the nearest project marker or
the script directory as the root. Use the normal `vim.lsp.buf` commands for
formatting, hover and navigation.
The Neovim integration also opens blueprint reference listings when
`vim.lsp.buf.definition()` leads to a saved UI asset.

When [nvim-dap](https://github.com/mfussenegger/nvim-dap) is on the runtime
path, the setup registers a launch configuration for the current Blit script.
Use `:DapContinue` to launch or resume. Supply `language_server` and
`debugger` strings in the setup table to use full SDK executable paths.
