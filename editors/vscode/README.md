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

Install the Blit SDK from the same release as the extension and place its
`bin` directory on `PATH`. For an SDK in a different location, set
`blit.languageServer.path` and `blit.debugger.path` to the corresponding
executables. Update those settings after upgrading the SDK if its location
changed, then reload the editor window.

Open the entry script and run **Debug current Blit script**. A launch
configuration can supply a project root, arguments, virtual time, or a path
for a crash report.

Run **Blit: Profile Current Script** to collect a JSON report from the open
script. Choose the destination when prompted. Set `blit.profiler.path` to use
a profiler executable outside `PATH`.

This extension is built and distributed with the local Blit release tooling.

## Project manifests

`blit.project` opens as JSON. The extension bundles the matching SDK schema
for offline property and enum completion, hover descriptions and validation.
No workspace settings or `$schema` property are needed. An explicit `$schema`
uses the editor's normal schema resolution.
