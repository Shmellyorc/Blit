## Entry lifecycle

When does a player get its sprite? Blit runs imported files before it calls the main file’s `enter()`. If you load a sprite sheet in `enter()`, wait until after that load to create animations that use the sheet.

Keep movement in `update` and drawing in `draw`. Release the resources your game owns in `exit` on a normal shutdown. Imported modules can initialize their own shared resources in `enter` and release them in `exit` when the application finishes.

## Switch statements

A door might open with any of three keys. Use one `case` for all three, then handle a locked door in `else`. Blit checks the cases in order and runs the first match.

Put the most specific match first if two cases could accept the same value.

## Programs and bindings

Start with a counter for the player’s score. The first assignment creates the variable. Each later assignment changes its value. Try printing the score before and after a pickup.

Use `:=` to declare a variable and `=` to change it. A second declaration in the same block is an error.

## Types and numbers

Use whole numbers to count coins and fractional numbers to move a sprite. A position has two coordinates, so keep them together in a `vec2`. Use an array for an ordered inventory and a dictionary to look up an item by name.

Copying a vector gives you a separate position. Reading an array from a dictionary gives you access to that same array. Keep its owner alive while you use it.

## Expressions and evaluation

A health bar needs a fraction between empty and full. Group the calculation with parentheses so each part happens in the order you expect. Check the maximum health before dividing by it.

Put a safety check on the left of `and`. Blit skips the right side when the check fails.

## Functions and control flow

Put a rule such as damage calculation in one function. Call it for each enemy and return the new health. This keeps the rule in one place even when attacks come from different sources.

Write ordinary arguments first. Give later arguments names when two numbers could easily be confused.

## Errors

What should happen if a save file won’t load? Catch the error where you can offer another choice. Let it reach the caller if that caller has the information needed to recover.

Use `defer` just after opening a resource when the function should release it on every way out, including an early return.

## Imports and exports

Give the score its own file so the HUD and the game can share the same total. Export the operations the rest of the game needs and leave the running total private.

Importing a file runs its top-level code and its optional zero-argument `enter`. Keep shared images owned by that module and free them in its `exit`. Other modules and instances can borrow those images across scene changes.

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

BlitLS helps your editor suggest fields and jump to definitions. Open the project folder and try completion on a value whose type you know, such as a vector.

If the editor lists different arguments from the compiler, check that both tools come from the same SDK.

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

Open the folder that contains your game. Set up one SDK for checking, formatting and debugging. Follow a function to its definition, then run the same script from a terminal.

When a tool works in a terminal but the editor cannot find it, restart the editor after changing PATH or set the executable path explicitly.

## Resource conventions

When you load an image you decide when it goes away. A function that draws the image can use it without taking over cleanup. That kind of access is called a borrow.

Free each resource you own once, after its last use. If you only borrowed a value, leave cleanup to its owner.

## Window and drawing surface

Choose the size of the world you want the player to see. For pixel art, try drawing at 320 by 180 and opening a window twice that size. The drawing coordinates stay the same.

When you define a draw callback, Blit presents the frame for you. Call `window.present()` yourself only in a manual loop.

## Monitors

Use the primary display for a first launch. If you let players choose another display, check which ones are connected before applying a saved preference.

A monitor can disappear while the settings menu is open. Refresh the list after a display event and handle a rejected move.

## Canvases

Draw the background of a menu once, then draw that canvas behind the changing labels. Repaint it only when the background changes.

Switch back with `draw.target(nil)` before drawing to the window. Free both the canvas and any separate images you created from it.

## Cameras

Move the camera to follow the player instead of subtracting the player’s position from every sprite. Convert a mouse click to world coordinates before testing which object it hit.

Call `draw.camera(nil)` before drawing the score. That keeps the HUD in the same place as the player moves.

## Fonts and text

Measure the label before you center it. A longer translation may need another line, so measure with the same font, size and wrapping width you plan to draw with.

Free each font handle you obtain, including the one returned by `font.default()`.

## Clips and masks

To draw a shrinking health bar, clip a full bar to the width that remains. For a round portrait or a soft edge, use a mask that controls which pixels show through.

Pair each pushed clip or mask with `blit.pop_clip()`. Otherwise the next sprite can be cut off too.

## Palette operations

Give two teams different uniforms from one sprite. Collect the colors you want to change, choose replacements in the same order and check the result against the original.

Release the arrays you keep for the palette and any new image returned by a color operation.

## Blend modes

A torch can brighten a wall by adding light to pixels already on screen. Draw the wall first, select the blend mode, then draw the light.

Switch back to ordinary alpha blending before drawing labels or menus.

## Texture mapping

A flat image can become a tiled wall, a waving flag or a road that narrows toward the horizon. Pick the effect first, then choose the part of the screen where it should appear.

Try the [Mode 7 road](/examples/road/). Change the camera height and leave the road texture alone to see how the projection works.

## Image effects

Try drawing the same sprite twice, once normally and once with a color or visibility effect. Both draws can use the same source image.

Use an effect for a temporary change such as a hit flash. Edit the image itself when you want the change to appear in a saved file.

## CPU images

Use an image when you need to read pixels, change a tile or save the result. A slice gives you a rectangular part of a sheet that you can keep after freeing the sheet.

Repeated loads can share pixel data. Editing one loaded image leaves the others alone. Free each image separately.

## Rigid-body physics

Start with a world, a ball and a floor. A body tells Blit how an object moves. Its shape tells Blit where a collision can happen. Step the world and check where the ball lands.

Use manual stepping for a repeatable test. Release joints and bodies before freeing the world.

## Audio playback

A sound is the clip you load. A voice is one play of that clip. Load a coin sound once and play it for every pickup, even if the previous chime is still ringing.

Use a voice to stop or fade just one play. Freeing the sound leaves voices that are already playing alone.

## Input

A jump should happen once per press. Walking should continue for as long as the player holds a direction. Compare the two checks in the first example.

Use actions when players can rebind a control. The movement code can ask for the same action whether it comes from a key or a gamepad.

## Sprite animation

Cut a sprite sheet into frames and give each sequence a name. Share that definition across characters and create a playback instance for each character that needs its own timing.

Pause one instance and check that the others keep moving. Free the instances and the animation definition when you leave the scene.

## Tween timelines

Use a tween to slide a menu into view over a set time. Put tracks in a sequence to play them one after another, or in parallel to change several properties together.

A tween borrows the object it animates. Freeing that object cancels the tween. Free the tween handle too.

## Tilemaps

A tile layer tells you what to draw. An entity layer can tell you where to create the player. In LDtk or Tiled, give each layer a useful name so your code can find it even after you reorder the map.

Use the layer’s name for lookup and its type to decide what to read. Free a layer information dictionary after you finish inspecting it.

## Pathfinding

Start with a grid of walkable cells and mark the walls. Once the character can get around obstacles, give mud a higher cost and see which route it chooses.

A route can become outdated when a door closes. Update the navigation data and request a new route before moving again.

## Particles

Use one emitter for a trail or a burst of sparks. Choose a maximum count, emit a few particles and advance time until they disappear.

A particle’s position in the live list can change as others expire. Free the emitter when the effect is finished.

## Runtime statistics

Take a snapshot before entering a room and another after leaving it. Compare live resource counts to see what survived the transition.

The snapshot itself is a dictionary. Free it after reading the fields you need, especially if you sample every frame.

## Resource inspection

Inspect an image when the wrong sprite appears, or check the state of a load before switching levels. A snapshot describes the asset at the moment you ask.

Free the snapshot separately. It is safe to keep using the original asset afterward.

## Retained UI

Create the menu once and keep its root while the menu is open. Each frame, update the tree with player input and draw it. Connect button signals to the functions that should run when a player clicks.

After you attach a child, its parent handles cleanup. Free the root when you close the menu. A detached child needs a new parent or a separate call to free it.

## Layered scenes

Keep gameplay in one file and a pause menu in another. Add the menu above the game, choose which layer receives input and close the menu to return to play.

Each scene instance has its own state. Save the instance you plan to close if more than one copy of the same scene can be open.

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

Keep the entry file, output name and asset rules in `blit.project`. Build from the project folder first. If an asset works during development but vanishes from the package, check which paths the manifest includes.

Use the schema that matches your SDK. Settings added in a newer SDK may be absent from an older compiler.

## Compiled programs

Run the same script from source and as a compiled program. Give both runs the same level name and compare what they print. This separates a packaging problem from a change in game logic.

Use the compiler and player from the same SDK. A newer compiled file may need a newer player.

## Build a game

Build a standalone copy before sharing a project. Start with the default settings, then create profiles if the demo and full game need different files.

Test from a fresh folder containing only the output. Keep the launcher and its companion files together.

## Runtime targets

Select the platform your players use. Desktop builds include a player for the chosen system. The {{sdk}} also supplies browser players for WASM32 and WASM64.

The browser memory mode sets a growth limit. A game starts smaller and grows as needed. The browser still has to support the chosen target.

## Build an expansion

Package a bonus level separately from the main game. Set the destination game ID, build the pack and inspect it before trying to load the level.

Test with a clean copy of the base game. That catches resources the expansion was reading from your development folder.

## Optional Steamworks bridge

Start by testing the game without Steam. Once that path works, load a bridge built for the target platform and check whether the service starts.

The local bridge and a running client serve different roles. Having the library on disk does not guarantee an active session.

## Migrating to Blit 0.3.0

Make a copy of the project before updating it. Run the compiler on the entry file, fix the first error and repeat. Then play through startup, a scene change and shutdown.

Keep your old SDK and a known save until you have checked the new build. Use the edition selector to look up earlier behavior.

## Build and test

These steps build the SDK itself. To make a game with an installed SDK, start with [Your First Game](/docs/). To check a source change, run the smallest test that covers it before running the whole suite.

Check which tests were actually available in your build. A missing optional component can change the set of tests.

## Blit 0.1.0 platform evidence

This record describes the machines used to test Blit 0.1.0. Use the commands to identify your own system, then compare the relevant operating system, processor and graphics device.

For current downloads, use the platform list on the Downloads page. Historical test results describe the older build only.

## Performance workload

Use the same simulation to compare two builds. Run the interpreter first and save the checksum and profile. Repeat with the other execution settings before drawing conclusions about speed.

Check the final state before comparing timings. A faster run that did less work is a different test.
