# Blit for VS Code and VSCodium

Open a Blit project folder to get syntax highlighting, compiler diagnostics,
completion, formatting, definitions, references and rename for `.bl` files.
Use **Go to Definition** on a built-in type such as `vec2` to read its local
API reference. Completion and signature help show the arguments to supply
for instance methods and supported static calls.

Use the official snippets from the suggestion list or **Insert Snippet**.
Type `forcond` for a conditional `for` loop. Use Tab and Shift+Tab to move
between fields. Select code before inserting the Region snippet to wrap it,
then use the gutter to fold it. User and workspace snippets remain available.
Enable `blit.completion.functionArguments` to insert a call with editable
required arguments when completing a function.

## Set up the SDK

Extract the whole Blit 0.4 SDK. Open the folder containing `blit.project`
and run **Blit: Doctor**. The report lists the four tools, their SDK version,
launch checks, schema files, project entry and running language servers.
If you installed the SDK elsewhere, add its `bin` directory to your editor's
`PATH` or set `blit.compiler.path` to the full path of `blit` in User Settings.
The extension locates the other tools beside it. Run **Blit: Restart Language
Server** after replacing the SDK.

For VSCodium, use **Extensions: Install from VSIX** in the intended profile.
A portable installation uses the same extension. Keep its data directory
and extensions in place when updating. Open each project as a separate
workspace folder. Each gets its own language server.

The Advanced settings for `blit.languageServer.path`, `blit.debugger.path`
and `blit.profiler.path` override individual executables. Keep all overrides
in the same SDK. Clear stale paths to restore automatic selection.

Open the entry script and run **Debug current Blit script**. A launch
configuration can supply a project root, arguments, virtual time, or a path
for a crash report.

Run **Blit: Profile Current Script** to collect a JSON report from the open
script. Choose the destination when prompted and let the script exit to
finish the report. Set `blit.profiler.samples` to limit retained frames.
Enable `blit.profiler.gpu` to measure GPU completion on supported systems.
Fence waits can change frame timings.

This extension is built and distributed with the local Blit release tooling.

## Project manifests

`blit.project` opens as JSON. The extension bundles the matching SDK schema
for offline property and enum completion, hover descriptions and validation.
No workspace settings or `$schema` property are needed. An explicit `$schema`
uses the editor's normal schema resolution.
