## Entry lifecycle

Blit starts with the files your game depends on. An imported module finishes its top-level code and optional `enter()` before the file that depends on it starts. The same dependency can serve several scenes without reloading its shared resources each time.

Keep shared module assets alive until shutdown. Scenes and the entry finish their cleanup before the imported modules release their resources.

## Switch statements

A `switch` is a choice based on one value. A door can compare its key against several accepted values while keeping the success code in one case. Each matching body has its own scope, so its temporary variables stay local to that choice.

Blit evaluates the selector once and takes the first match. For decisions that combine unrelated conditions, an `if` chain usually expresses the rule more directly.

## Programs and bindings

A binding gives a value a name in the current scope. Use `:=` to declare it and `=` to update it. A type annotation also determines what can be assigned later and, for types with defaults, what the binding contains before any explicit assignment.

Use a named dictionary when several fields describe the same kind of object. Each instance has its own state, and factories and receiver methods give callers a consistent way to create and work with it.

## Types and numbers

A value such as a number, color or vector can move between bindings without sharing mutable collection storage. An array or dictionary instead has an owner. More than one expression can refer to that same allocation, and freeing its owner affects every borrow.

An array is useful when position matters. A dictionary is useful when the key matters. In either case, follow the owner of a nested allocation.

## Expressions and evaluation

Precedence tells Blit how to group an expression. Evaluation tells it which parts actually run. Both matter when a calculation includes a function call or when an operand is only valid after a condition succeeds.

A short-circuit condition can protect a later operation. In `maximum > 0 and health / maximum < 0.25`, the division runs only when the maximum is positive.

## Functions and control flow

A function gives a rule a name, inputs and a result. The same damage calculation can serve enemies, traps and a unit test. Defaults describe ordinary calls, while named arguments show what a particular caller has chosen to override.

A region folds source in the editor. The surrounding block still controls the lifetime and scope of its variables.

## Errors

A runtime error leaves the current block and looks for a matching `catch`. Handle the error where the program can recover, such as at the menu that can offer another save slot. Defers run as the block unwinds, so temporary resources can be released before recovery begins.

A coroutine keeps its registered defers while it waits. They run when the coroutine returns or is canceled.

## Imports and exports

A module gives related code one place to keep state. A score module can export operations for reading and adding points while keeping its counter private. A second import uses the same instance of an ordinary module for this run.

Initialize shared assets in the module that owns them. Its dependents finish their cleanup first, which is why a borrowed image can survive several scene changes without having to be loaded again.

## Internal graphics shaders

You can draw a gradient without writing a shader. Pick two colors and the area they should cover. The first listing is all you need for a game.

The verification steps are for people building Blit from source. You can skip them when using a packaged SDK.

## Diagnostics

Start with the first error. Read the file name, line and column, then compare the underlined code with the example for that error number. Fix one cause and run the check again.

A successful `--check` means the program compiled. Run it to check things that depend on a file, device or runtime value.

## Formatting

Preview a script with `blitfmt` before rewriting it. Once the layout looks right, format the saved file and run the check again to confirm there are no changes left.

Use `--check` in a build script. It reports differences without modifying anyone’s work.

## Language server

BlitLS uses the same language and library information as the compiler. The editor uses that information to look up names, draft calls and show which parameter a cursor is editing. The formatter and debugger are separate SDK tools.

Match the editor tools to your SDK. This edition covers named argument suggestions, active parameter highlighting and Import Quick Fix in 0.4.0.

## Execution backends

The same game can run in the virtual machine, compile some functions while playing or compile them when you build the game. Use one repeatable scene to find out whether a different setting helps.

Check which functions actually ran as native code. A request to use JIT can still leave work in the virtual machine.

## Debugger and ownership

If a sprite disappears after a scene change, pause just before the change. Inspect the image, step through cleanup and look for the line that freed it. A variable can still have a name after its resource has gone away.

A breakpoint stops before the selected line. Step once to see what that line changed.

## Crash reports

Save a report when a game stops outside your normal error handler. Start with a successful run so you know where the report goes and how a normal exit looks.

A report can have no source location if the program stopped before Blit recorded one. Keep the command and the build that produced it.

## Profiling

Choose a scene you can play the same way twice. Record a profile, find the calls that take the most time, then repeat after one change. Compare the same part of each run.

Keep startup measurements separate from steady play. Loading textures during the first frame can hide a small change in update time.

## Editor integration

The extension supplies editor commands and snippets. The SDK supplies the compiler, language server, formatter and debugger. They work together, so the version of the language server determines which syntax and library calls the editor understands.

For side-by-side SDKs, set the language server and debugger paths explicitly. That lets a stable project use its own tooling while you try the 0.4.0 editor features in another workspace.

## Resource conventions

A resource handle identifies a live object, such as an image, file or socket. A loader often returns a new owned handle, while a query can return a borrow or a separate inspection snapshot. Look at the return contract to decide who is responsible for cleanup.

An owner can move without changing the underlying object. A borrow can still read or use that object while its owner is alive. Freeing the owner invalidates outstanding borrows, even if they are stored in variables or callbacks.

## Window and drawing surface

The OS window, physical pixels and logical drawing surface describe different sizes. With a 320 by 180 logical surface, the game can position a sprite at the same coordinates on both a small window and a high-density display.

The viewport determines how that surface fits the window. Use the window's coordinate conversions for input and choose the sampling policy to suit the art. The automatic loop presents the completed frame after drawing.

## Monitors

Use the primary display for a first launch. If you let players choose another display, check which ones are connected before applying a saved preference.

A monitor can disappear while the settings menu is open. Refresh the list after a display event and handle a rejected move.

## Canvases

A canvas lets a draw pass produce an image for a later pass. Drawing a menu background once and compositing it under changing text saves the work of painting the whole background again.

A pass has one current destination. Switch targets before sampling the result. Canvas size, pixel density and sampling determine how that result looks when you scale or composite it.

## Cameras

The camera defines what part of the world a view can see. Moving the camera changes where each world point appears on screen while actors keep their world positions.

Picking runs the mapping backwards. Convert the pointer through the same camera and view as the world draw. Clear the camera when drawing a HUD whose position belongs to the screen.

## Fonts and text

Text layout chooses glyphs, line breaks and alignment before it draws pixels. The same sentence can need a different amount of room after translation or with a different fallback font.

Use the same font, size, spacing and wrap width for measurement and drawing. Keep the font alive across both operations.

## Clips and masks

A clip limits drawing to part of the target, while an image mask can give the visible area a soft edge. A health bar can draw the same full bar at every value and vary only the portion that survives clipping.

The clip stack affects later draws too. Keep a clip around the pass it belongs to and pop it before drawing anything outside that pass.

## Palette operations

A palette effect maps source colors to replacements. A shared sprite can display different team colors while keeping the same shape and frame data.

Check whether the operation changes drawing or returns a new image. A returned image or palette array needs its own owner if you keep it.

## Blend modes

A blend mode describes how a source draw combines with the pixels already in the target. An additive torch needs the wall underneath it first. The same torch drawn before the wall produces a different picture.

Keep blending decisions local to a pass. Restore ordinary alpha blending before drawing UI that should preserve its original colors.

## Texture mapping

Texture mapping decides which part of an image each destination pixel samples. Repeating those samples fills an area with a tile. Changing the mapping across rows can make a flat road appear to recede.

Blit can place a source in an atlas or a separate texture. Placement, wrapping and filtering matter most near the edges of a sampled region.

## Image effects

A draw effect changes how a sprite appears in a pass. A hit flash can reuse the same image and animation as an ordinary draw. Editing image pixels suits a change you want to keep or write to a file.

Both approaches can use a shared source. Give a separately returned image its own owner and release it when it is no longer needed.

## CPU images

An image can supply a texture for drawing and still expose pixels for editing or saving. Repeated loads can share cached data until a handle needs its own changes.

A slice is a handle for a region of an image. It can outlive the source handle. Release each owned handle separately.

## Rigid-body physics

A body represents motion. Its shapes tell the solver where it can touch other bodies. A world advances those bodies together, which is why moving a sprite and stepping its physics body are separate operations.

Use fixed steps for simulation and world queries for tests against the current shapes. Draw from the simulated state. A body found through a query can be borrowed even when the query result itself is yours to free.

## Audio playback

A sound is the material you load. Each play creates a voice with its own playback state. Two pickups can ring together because their voices share a source without sharing a cursor.

A bus adjusts a group of voices. Control an individual voice for a seek, stop or fade. A saved completion signal lets a coroutine continue after that particular play finishes.

## Input

Input has a duration and a transition. Walking usually follows held state, while taking off starts on a press. Blit also lets one consumer claim a press for a short time, which can make a jump entered just before landing count.

Actions give game code a name for the player's intent. Bindings and contexts decide which controls feed that name. Gamepad initialization happens when an operation first needs it.

## Sprite animation

An animation definition describes which frames go together. Instances hold progress through that definition, so two actors can use the same artwork while playing at different times.

Decide where the shared definition should live. An actor can own its playback instance while the scene or a module keeps the definition available.

## Tween timelines

A tween moves a property from one value to another over time. Sequence tracks wait for earlier tracks. Parallel tracks advance together. This is useful when a few timed changes should behave as one animation.

A tween can borrow its target, so ending a scene can end its playback too. Await the run if later work depends on completion or cancellation, then release the tween handle through its owner.

## Tilemaps

A map describes what a level contains. Tile layers feed drawing and collision, while entity data can guide what gameplay objects you create. Named layers give code a stable reference when an editor changes their order.

Refresh generated collision or navigation if an edit changes what their copies of the map should contain.

## Pathfinding

Navigation combines where a character can fit with the cost of getting there. A long route around mud can be cheaper than a short route through it. A character with a radius also needs clearance along the route.

Use grid cells for turn-based movement and fractional waypoints for free movement. When terrain changes, update the navigation data before making the next plan.

## Particles

Use one emitter for a trail or a burst of sparks. Choose a maximum count, emit a few particles and advance time until they disappear.

A particle’s position in the live list can change as others expire. Free the emitter when the effect is finished.

## Runtime statistics

Take a snapshot before entering a room and another after leaving it. Compare live resource counts to see what survived the transition.

The snapshot itself is a dictionary. Free it after reading the fields you need, especially if you sample every frame.

## Resource inspection

An inspection result describes a loaded resource at the time you ask. Preloading handles a different problem by letting work begin while another scene remains interactive.

A preload batch owns pending work. Taking a completed item produces an independently owned handle. This is what lets a loading scene hand its results to a scene that will outlive it.

## Layered scenes

A scene instance owns its own top-level state and runs its own callbacks. Ordinary imports are shared, so a HUD and two instances of a room can still draw with an image owned by one module.

Activity, visibility and input are independent. A pause menu can leave the world visible while stopping updates and keeping input for itself. The host applies queued lifecycle changes at a boundary where callbacks can finish safely.

## Localization

Give each message a key such as a crate count. Choose a language and pass the count to the translation so each language can choose its own plural form.

Check zero and one as well as larger numbers. Different languages group those counts differently.

## ENet multiplayer

Run a host and a client on your own machine first. Wait for the connection event before sending a ready message. Then test what happens when one side leaves.

A peer is usable only while connected. Free the host when you finish the session.

## Remote procedure calls

Use a remote call when one player needs another machine to run a named function. Register the handler on the receiving side before you send the request.

Use a notification when no reply is needed. Keep processing network events while waiting for a result.

## TCP and UDP

TCP delivers bytes in order. UDP sends separate packets that may be lost or arrive out of order. Start with a local connection and print what the receiver gets.

One TCP read can return part of a message. Keep unfinished bytes for the next read and free the socket when you finish.

## HTTP and WebSockets

Use HTTP to fetch a score list. Use a WebSocket when both sides need to send updates over the same connection. The examples run against small local servers.

Start the matching server in a second terminal first. Keep polling while a request is pending and release the handle when done.

## Steamworks

Check whether the Steam client and bridge are available before offering online features. Decide how much of the game a player can use offline.

An unavailable client should be a case you test. Live achievements and lobbies require an authorized application.

## Core

Use these functions directly in a script. Start with an inventory. Count the entries, read a missing item with a fallback and remove an item when the player uses it.

If you remove a child that the collection owned, you now decide when to free it. Removing a borrowed child leaves that decision with its original owner.

## Math

A potion should heal the player without pushing health past the limit. A menu selection should wrap around when the player moves past the last item. Choose the operation that matches what should happen at the edge.

Try values just below and just above each limit. A clamp stops at the limit, while a wrap continues from the other end.

## Text

Clean up a player name before displaying it. Trim the spaces around it, choose the letter case and keep the returned string. The original text stays unchanged.

Splitting text creates an array. Free the array after you have joined or displayed its entries.

## Geometry

To decide whether a player picked up a coin, compare the player’s position with the coin’s radius. Use a rectangle instead when you need to check a click against a button.

Both shapes need to use the same coordinate system. Convert the pointer position before testing an object in a moving world.

## Spatial indexing

When a tower looks for enemies, ask the index about the area within range. Give each enemy an ID and update its entry as it moves.

Remove an enemy from the index when it leaves the game. Release query results after each search and free the index when the level ends.

## Grid

Board games need a way to turn a click into a cell and find nearby moves. Start with one row, then try neighbors with and without diagonals.

Decide whether diagonal moves are legal before calculating range. Free any arrays of cells you keep after a query.

## Random

Use a seed to replay a sequence of rolls. Give level generation its own generator so that picking a random reward cannot change the next room.

To reproduce a bug, record the seed and make the same calls in the same order. Free independent generators when finished.

## Noise

Sample neighboring points to make hills instead of choosing each height independently. The distance between samples changes how quickly the terrain rises and falls.

Keep the seed fixed while changing the spacing. This makes it easier to see the effect of one setting.

## Easing

An inventory panel can start quickly and slow down as it reaches the edge. Divide elapsed time by duration, apply a curve and use the result to move between the start and end positions.

Compare two curves halfway through the same motion. The endpoints alone won’t show how they feel.

## Paths

Build asset names from a folder, a file name and an extension. Keep paths relative to your project when you plan to distribute the files with the game.

Joining a path only builds a string. Check that the file exists when you try to open it.

## Files and streams

Read a whole file for a small setting or open a stream to read a section of a larger save. Use the matching file mode so an update doesn’t accidentally replace existing data.

Free an open file after its last read or write. Release any byte arrays you kept from it separately.

## Binary primitives

Use a byte buffer when the layout matters, for example when a packet starts with two 16-bit numbers. Choose the size of each field and write down where the next one starts.

The second 16-bit value starts two bytes after the first. Read each field with the same byte order you used to write it.

## JSON

Turn a settings dictionary into text you can inspect in an editor. Decode the saved text and check that each value has the type your game expects.

A JSON document can contain a single value, an array or an object. Free decoded collections after using them.

## Compression

Compress a block of save data and compare its size with the original. Decode the result and check that the bytes match before using it in your game.

Set a limit on the size of the decoded data. A small compressed file can expand into a much larger array.

## Asset archives

Keep a level and its art together in one archive. Read an entry by name or mount the archive so the same asset paths work through the file API.

Finish writing before you reopen the archive. Keep a separate copy of your source assets for editing.

## Expansion packs

An XPack adds content to an existing game. Inspect the game ID and contents before mounting a pack. A mounted pack can provide assets and, when allowed, scripts.

Treat a pack that contains scripts as code. Only enable those scripts when you trust their source.

## Dates

Use a calendar date for the time shown next to a saved game. Keep the timestamp when you need to sort saves and choose the display offset when you show the date.

Use elapsed game time for a cooldown. Changing the system clock should not give the player an extra turn.

## System

Read command-line arguments to start a particular level while testing. Check the platform and build tags when something should work differently in a demo or on another device.

Give the player a way back from a file picker. Cancelling a dialog is an ordinary outcome.

## Tests

Pick one rule you can check without a window. Give it a starting score, apply a reward and compare the result with the score you expect.

Run each test alone and with the folder. Clean up any resources it creates so the next test can start fresh.

## Time

A pause menu should still respond while the game is frozen. Use scaled time for gameplay and unscaled time for a menu transition that needs to finish during a pause.

Start a timer before waiting for it. Keep it alive until the wait finishes, then free it.

## Project manifests

The project manifest is the agreement between your source tree and your package. It gives the game an identity, tells the publisher which entry to compile and describes which assets and targets to include.

A file can load from the development tree and still be missing from a package. Compare the asset rules and test from a clean output directory to find that difference.

## Compiled programs

Publishing separates game source from the player that runs the compiled program. Image format and runtime features set the compatibility boundary. A packaged game also needs the assets that its scripts resolve at runtime.

Use a compiler and target player from the same SDK. Replaying from a directory containing only the package helps expose accidental dependencies on source files.

## Build a game

A build takes a script, project options and selected assets and produces a runnable package. Profiles let a demo and the full game share source while choosing different entry points or files.

Test from a clean output folder. Dynamic asset paths that work in the source tree can fail if the package omitted their files.

## Runtime targets

Desktop packages pair the game with a player compiled for the target operating system and architecture. Browser packages pair it with a WebAssembly player, loader and browser-specific graphics choices.

Test browser startup, resizing and saves on your chosen target. The browser supplies those services.

## Build an expansion

An XPack adds material to a game already installed. Its target game identity tells the base game which pack belongs to it, and mounting the pack makes its assets available through the virtual filesystem.

Keep the pack with a known copy of the base game for testing. Use a clean folder to catch assets that happened to resolve from your development tree.

## Optional Steamworks bridge

Start by testing the game without Steam. Once that path works, load a bridge built for the target platform and check whether the service starts.

The local bridge and a running client serve different roles. Having the library on disk does not guarantee an active session.

## Migrating Blit projects

Moving to a new SDK can change how source compiles, how a call behaves or which player a compiled program requires. The migration chapter groups those differences so you can identify which ones affect an existing project.

Keep a working build and save from the older SDK. On the new build, exercise startup, one scene replacement and shutdown as well as compilation. Those paths expose changes in ownership and timing.

## Build and test

These steps build the SDK itself. To make a game with an installed SDK, start with [Your First Game](/docs/). To check a source change, run the smallest test that covers it before running the whole suite.

Check which tests were actually available in your build. A missing optional component can change the set of tests.

## Blit 0.1.0 platform evidence

This record describes the machines used to test Blit 0.1.0. Use the commands to identify your own system, then compare the relevant operating system, processor and graphics device.

For current downloads, use the platform list on the Downloads page. Historical test results describe the older build only.

## Performance workload

Use the same simulation to compare two builds. Run the interpreter first and save the checksum and profile. Repeat with the other execution settings before drawing conclusions about speed.

Check the final state before comparing timings. A faster run that did less work is a different test.
