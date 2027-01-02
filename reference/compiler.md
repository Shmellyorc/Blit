# Compiler and diagnostic reference

## Internal graphics shaders

Game projects draw through the native Blit libraries. The runtime embeds its
own Vulkan SPIR-V, Direct3D 12 DXIL, and Metal shader source. Regenerate the
embedded header after edits to the runtime shader files with
`python3 tools/embed_shaders.py --dxc /path/to/dxc`. Add `--check` to compare the
generated data to the checked-in header. The current header was generated with
DirectX Shader Compiler v1.8.2505.1. Ordinary Blit builds use the embedded data.

The WebAssembly player also embeds WGSL for SDL_GPU's WebGPU backend. Include
`--tint /path/to/tint` when regenerating or checking browser shaders. The
current browser shaders use Tint at Dawn revision `1a75cb7f` to convert the
same SPIR-V stages, with each sampled texture followed by its sampler.
Include `--spirv-cross /path/to/spirv-cross` to generate or check the WebGL 2
GLSL ES 3.00 shaders from the same drawing source. The shader translators
are used offline and ordinary builds embed the generated files.

The lexer recognizes UTF-8 source and records half-open byte spans. The parser builds an arena-backed AST. Module loading resolves the import graph in dependency order. The compiler registers module declarations and generates per-function register bytecode with a parallel source map. Pure scalar expressions can fold at compile time. Arithmetic on known integral bindings uses a specialized opcode.

Before execution, bytecode validation checks instruction operands, branch targets, call and range metadata, source maps and register initialization across reachable paths. The VM keeps frames and registers on growable stacks and uses a shared constant pool. Its call limit is 1024 frames. The frontend diagnoses expression, block and import nesting beyond its supported depth of 128.

Switch statements with a dense range of constant integers or enum values use
a jump table. Sparse or nonconstant cases compare values in source order.
The bytecode validator checks table bounds, jump targets and register state
at every reachable branch.

Run `blit --check path/to/file.bl` to check loading, syntax, static typing,
entry callback signatures and bytecode without executing initialization or calls.
The language server checks open files as modules so imported functions can use
lifecycle names with ordinary signatures.

## Diagnostics

| Code | Diagnostic |
| --- | --- |
| BL0001 | A compiler or runtime allocation failed. |
| BL1001 | The source contains invalid UTF-8 or a NUL byte. |
| BL1002 | A token, numeric exponent, string or escape is malformed. |
| BL1003 | Syntax is invalid or nesting exceeds the parser’s capacity. |
| BL2001 | A type, conversion, return path or numeric literal is invalid. It also reports a `using` target that is not a named dictionary or an enum initializer with no default member. |
| BL2002 | A declaration, binding, call or control-flow statement is invalid. This includes duplicate named dictionary fields and circular `using` declarations. |
| BL2003 | A discarded collection result may leak. |
| BL2004 | Blit releases the unused result of a recognized byte-producing call, `color.to_hsv()`, or an enum type’s `names()` or `values()` call. |
| BL3001 | A source file, import or export is invalid or inaccessible. |
| BL3101 | The language server found a literal path to a missing file or directory that the API requires locally. |
| BL4001 | An internal bytecode invariant failed validation. |
| BL4002 | A compiled program could not be read, decoded or matched to the player ABI. |
| BL4101 | A publishing option, project file or packaged game could not be processed. |
| BL5001 | An operation failed during execution. |
| BL5002 | A developer-owned allocation remained after normal shutdown. |
| BL5004 | Debug allocation history could not record every release. |
| BL5201 | A translation key was absent from the active and fallback catalogs. |
| BL6001 | A formatting check failed or formatted output could not be saved. |
| BL6003 | A crash report file could not be created or finished. |

The default text format shows numbered source snippets and carets for primary and
related spans. `--color=auto` honors `NO_COLOR` and `TERM=dumb` and uses color on
supported terminals. Override the policy with `--color=never` or `--color=always`.
Runtime traces are ordered from the innermost frame out. When a coroutine or
callback runs independently of its caller, the trace labels captured origin frames.
Recoverable native call failures include the operation name when available.

For an unresolved import, the location points to the script that contains
the import. Both `blit main.bl` and `blit --check main.bl` report independent
import failures together. A quoted path starts beside the importing file
unless it begins with `/`, which selects the project root. For a bare name,
check the built-in libraries, the importing directory and the project root.
See [Import paths and aliases](language.md#import-paths-and-aliases) for the lookup rules.

Leak warnings on normal shutdown leave the program's exit status unchanged.
`blit test` treats leaked allocations in an otherwise successful test as a
failure. A fatal error keeps its original location and stack trace as the
runtime unwinds defers. Fatal errors and forced debugger termination suppress
leak warnings.

BL5001 identifies borrowed releases, repeated releases and stale access when
those operations can be distinguished. BL5002 identifies a remaining owning
allocation, including temporary owning arguments passed straight to a borrowed
script parameter. Keep the original owner accessible, or create the resource
inside the factory that returns its owner. Use `--debug-memory` to include
available previous release and ownership transfer locations, including the
owning collection's allocation site.

`blit --diagnostics=json FILE.bl` emits one UTF-8 JSON object per diagnostic on
standard error, including compiler warnings. Script output continues to use standard
output. Each event has `version` (currently `1`), `severity` (`error` or `warning`),
`code`, `message`, `location`, `help`, `nativeOperation`, `related`, and `trace`.
Memory diagnostics can also include `resourceKind`, `memoryOperation` and
`lifetime` when the runtime has that information.
`help`, `nativeOperation` and `location` can be `null`. A location has `file`,
`start`, and exclusive `end`. Each position has a zero-based `byte` offset and
one-based `line`, `column` (Unicode code points), and `utf16Column` values.
Related entries have `message` and `location`. Trace entries have `function`,
`location`, and the boolean `asyncOrigin`.

If `scene.add` or `scene.replace` compiles a source file and compilation
fails, the diagnostic keeps the compiler code, message and original
source span, including locations in nested imports. The trace identifies
the call that requested the scene. A caught error still provides the
scene context in its string.

Use `--debug-memory` to retain allocation and release sites across handle reuse.
Stale-reference diagnostics can then identify both sites. Shutdown leak warnings
can report the location of a still-live allocation in either output format.

The debugger also enables this history. Blit keeps a record of each release
until the runtime shuts down. A loop that repeatedly creates and frees objects
can therefore increase process memory even when the live object count stays
flat. For a representative memory measurement, run outside the debugger
without `--debug-memory`.

## Formatting

`blitfmt FILE.bl` prints formatted source. Use `blitfmt -` for standard input.
`blitfmt --check FILE.bl [...]` exits with status 1 for files that need formatting
or cannot be formatted. `blitfmt --write FILE.bl [...]` updates changed files
using staged replacement. Syntax errors leave the source file intact.

The formatter uses four spaces per nested block or delimiter and regularizes
spaces around operators and separators. It preserves existing line breaks inside
compact or multiline expressions, collapses consecutive blank lines to one,
and uses LF line endings. Literal text and comments are preserved. Formatted
source must lex to the same token kind and spelling sequence before it is returned.

## Language server

Run `blitls` or `blitls --stdio` as a Language Server Protocol client subprocess.
Messages use UTF-8 JSON-RPC with `Content-Length` framing. Positions use zero-based
UTF-16 code units. The server uses full document synchronization and provides
compiler diagnostics, completions, type hover, signature help, definitions,
references, rename and whole-document formatting. Diagnostics include compiler
ownership warnings and related locations for errors in imported modules.

BlitLS sees the code you are editing before you save it. That includes
an imported file with changes still open in another buffer. Set the
project root to an existing directory so the server can find modules
and assets around those buffers. It uses inferred and declared types
to suggest fields, methods and enum members, in addition to imports,
paths and public module members.
For a missing standard library import,
`textDocument/codeAction` can return a `quickfix` with one versioned
import insertion. Supply the current Blit `BL2002` diagnostic or place
the cursor on the library name in a call.
For an unfinished expression such as `image`, `image.` or `math.floor()`,
a cursor range at the name, after the dot or inside the empty call is
enough. The server checks unfinished expressions against the native
catalogue and current buffer. Unrelated diagnostics can remain after the edit. See [Editor integration](editors.md).
`textDocument/formatting` honors the client's indent
width from 1 to 16 and its choice of spaces or tabs. When syntax errors
prevent whole-document formatting, it returns edits only for intact,
independently parsed top-level statements on separate lines.

Clients with a read-only Markdown provider can set `builtinDocuments: true`
in `initializationOptions`. Go to Definition on a built-in type returns a
`blit-builtin` URI. Request its content with `blit/builtinReference` and a
`type` string such as `vec2`. The same SDK reference is available through
`blitls --builtin TYPE`.

References and rename use compiler bindings, including closure captures, named
arguments and other files under the project root. Workspace scans skip hidden
and generated `build` and `build-*` directories. Rename checks for known
declaration conflicts and rejects source errors in affected modules. Edit results
target statically bound identifier spans. Runtime strings and dynamic collection
keys may require corresponding edits. Library and language references are
installed under `share/blit/reference` for offline use.

## Execution backends

Run `blit game.bl` or `blit-player --bytecode game.blc` to let Blit select the
execution backend. Linux x86-64 and ARM64 SDKs built with `-DBLIT_ENABLE_MIR=ON`
use MIR where executable memory is available and a function is suitable.
The register-based VM handles all other execution. Pass `--no-jit` to run
entirely in the VM. The optional `--jit` flag explicitly requests MIR when
available. See the [publishing reference](publishing.md#build-a-game) for
automatic selection when building a standalone game.

MIR has a compilation cost the first time it sees a suitable function.
Generated C pays that cost at publish time. Both use the same analysis
to decide whether the native version can preserve the program's
behavior. It covers exact integers, binary64, vectors, branches, ranges,
packed integer reads and scalar or vector fields on borrowed packed
records. Some small calls can be inlined. A packed-record write can run
natively if later operations cannot fail after the write takes effect.

Argument binding, returns and ownership checks follow the same rules
on all paths. When a function or its current inputs cannot use a
native path, the VM handles the work and preserves source diagnostics.
Debug and crash-report sessions run in the interpreter.

Run `blitprof --output profile.json game.bl` to see whether native
execution was enabled, how many functions compiled, how many candidates
remained in the VM, and how many calls completed or fell back. The report
includes compilation wall time.

Use `blitprof --bytecode game.blc --aot /path/to/blit-native.so --output profile.json`
to measure generated C calls for a matching program image. Pass `--no-jit`
without `--aot` to profile VM execution. Inlined calls are included in the caller's
timing.

### String concatenation

Preserve [string addition and compound assignment](language.md#strings)
across the interpreter, MIR and generated C packages. String operations
use the shared VM path. Evaluate each operand once in source order.
Keep numeric addition distinct and never convert a mixed pair to text
implicitly.

A dynamic string value records its own byte length. Only the longest
prefix can extend into unused capacity. Growing beyond capacity or
extending an earlier prefix requires separate storage. Use the value's
length for comparisons, dictionary keys and bound methods, even when
another value has extended the same buffer. Release owned binary results
after storing or displaying them, including in the debugger.

Run `cli.concatenation`, the heap, diagnostics and debugger tests, and
the packaged backend comparisons when changing this path. Check that a
failed allocation reports `BL0001` and leaves the original strings intact.

### Player compatibility

Keep compiled images and published players compatible by capability. An SDK
version alone cannot distinguish development players from different builds.
Level 1 is the unmarked 0.4.0 baseline. Level 2 supports string addition.
The compiler sets the image flag `IMAGE_STRING_ADDITION` (bit 1) for string
`+`, compound assignments and addition of two `any` operands that could be
strings. Carry the requirement through imported modules and staged scenes.
Numeric addition, vector addition and interpolation alone retain the earlier
flags. Readers that only recognize the debug bit reject the new flag before
executing code. Preserve the existing image version rules for other features.

Level 3 includes level 2 and adds scene inspection. Append native IDs
without renumbering existing operations. Keep the previous native table
size in images that do not reference the new functions. Taking a function
value also requires the new table. Accept earlier table sizes when
reading compatible images. Preserve both player markers in the help text.

The publisher checks the selected executable, both Universal slices or the
selected Wasm memory variant before staging any target in a build group.
This check detects stale players even when their runtime descriptors match.
It does not authenticate binaries. Use trusted, complete SDK bundles.
For a new capability, record its requirement in the image, advertise it
in the players and test matching, stale and mixed bundles. Run
`program_image`, `runtime_bundle`, `game_package` and both browser widths.
Keep a working level 1 control for programs that need no newer operations.

### Dictionary implementation invariant

Every valid Blit runtime value must work as both a key and a value.
This is a permanent [language guarantee](language.md#dictionaries).
Do not introduce key or value type whitelists in parsing, type resolution,
literal lowering, bytecode validation, execution or optimized paths.
Enforce the declared types and normal lifetime rules. A
`dict[vec2, bool]` must accept a `vec2` from `grid.to_2d` directly.

Keep `value_equal` and `value_key_hash` consistent. Equal numeric
representations and both signs of zero must agree. Hash mutable keys
by identity, independent of their contents, allocation address or
ownership claim. Resolve every hash collision with equality. Recompute
cached hashes when a copy or load remaps a handle. Preserve insertion
order and [key lifetimes](library.md#dictionary-key-lifetimes).

Before changing hashing, equality, dictionary storage or representation,
run the complete dictionary suite on the current build. Repeat it after
the change in Release and sanitizer builds, including the source and
compiled program tests. From each configured build directory run

```sh
ctest --output-on-failure -R 'dict|enum|^heap$|^frontend$|^bytecode$|cli[.](copy|save_|temporary_collections)|lifecycle[.]ownership|program_image|backend[.]'
```

Keep the Pipeworks scene regression (`cli.dictionary_collision_map`) and
the mixed identity and collision cases (`cli.dictionary_identity_keys`).
Add coverage for new runtime value categories and rerun operation benchmarks.
A change that drops a previously valid type is a language regression.

## Debugger and ownership

Start `blitdbg --stdio` as a Debug Adapter Protocol subprocess. Launch takes
`program`, optional project `cwd`, script `args`, `stopOnEntry`, `virtualTime`,
and an optional `crashReport` path. The adapter supports source breakpoints,
conditions, continue, pause, terminate, and step into, over, and out. It shows
coroutines as threads, with each live stack and its locals, captures and globals.
Imported modules with globals appear under their import aliases. Scene frames
include the instance ID. Breakpoints in scene files become verified when an
executable line is reached. Expand collections, scene handles, and supported
native resources to inspect their fields and properties. The
`unhandled` exception filter stops on uncaught VM errors before the active frames
are unwound. Native operation names are available in exception details when known.
Breakpoints also work inside automatic instance and module lifecycle callbacks,
including before an exiting instance's owned resources are released.

Conditions and evaluation accept read-only expressions over literals, variables,
operators, and array or dictionary entries. Breakpoints stop before the line executes.

The `blit/ownership` request uses `start`, `releasedStart`, and `count` to page
through live and released allocations, up to 256 of each per request. Each entry
reports its generational handle, parent owner or root location, VM storage bytes,
and allocation and release sites when known. Live collection entries include
their sizes. The response includes allocation and native-resource counts, total
tracked bytes, and whether the release history is complete. Managed values in
the variable view show whether their binding or containing collection owns the
reference. The byte count includes heap slots and the data Blit stores for them.

## Crash reports

`blit --crash-report FILE FILE.bl` creates a new report file. Ordinary execution
writes the process exit code. On supported fatal signals or unhandled native
exceptions, the report records the reason and the latest available source,
function, and native operation. The process retains its abnormal termination
behavior. Linux qualification covers a real `SIGABRT` delivered to a running
Blit process. The record uses a null context before the VM's first recorded
instruction or if a fault interrupts context capture. Shutdown and crash reports
use the same versioned JSON file format.

## Profiling

`blitprof --output profile.json FILE.bl` measures a running script. Add `--gpu`
to measure GPU completion, `--warmup N` to exclude initial frame samples, and
`--samples N` to cap retained frame rows. Warmup and sample limits affect frame
rows only. Keep the report in a file to read it independently of script output
and runtime diagnostics.

Reports contain measured wall time, VM-thread CPU time, function call counts and
self and inclusive CPU time. A coroutine's time in suspended states is excluded
from its function totals. Native calls have separate inclusive timings, which
overlap their callers. The heap reports allocation and release counts, peak live
objects, sampled live storage, and live allocations before forced teardown.
Each presented frame reports draw calls, textured sprite quads, atlas pages,
physics steps, and mixed PCM frames. Aggregate physics timings measure CPU time
inside Box2D steps. Audio counts include the miniaudio engine's output callbacks.
The graphics totals include batches, texture switches, uploads, and submitted
tilemap items. Animation and particle totals report automatic scheduler ticks and
their CPU time. Look for the corresponding library and function names in the
native-call report to inspect manual updates, tilemap drawing, and asset loading.

With `--gpu`, Blit waits for SDL GPU submission fences and records elapsed time
from submission through observed completion. Those durations include driver,
queue, and fence-wait latency, and the waits serialize the measured submissions.
Collect ordinary CPU/frame profiles with the default GPU setting to preserve
asynchronous rendering. A null timing field represents a clock or sample that
was unavailable. A frame can report zero CPU time when the operating system's
thread accounting clock does not advance during that sample.
