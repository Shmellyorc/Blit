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
