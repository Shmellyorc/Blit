## animation

A frame sequence describes the art and timing that several actors can share. Each animator advances independently, so restarting one actor's walk cycle leaves the others where they were. Keep the definition alive while instances use it, and use `draw.blit` to draw an instance's current frame.

## archive

An asset archive groups the files you ship with a game. Opening an archive gives you a handle for inspecting its contents. Mounting one exposes its paths to ordinary resource loaders, which is why scripts can use the same relative names during development and in a package.

## array

An array gives each entry a position. Inserting or removing an entry can change the indices of later entries, so keep stable entity IDs separately. A slice owns its outer array and borrows managed children. Use a deep copy when you need the children to outlive the original owner.

## audio

A sound describes the source material, a voice tracks one play, and a bus changes how a group of voices is mixed. This separation lets a game reuse the same clip and still pause one voice or change the volume of every effect. A voice handle expires when its playback ends. Save its completion signal while the voice is live if a coroutine needs to wait for it.

## binary

Use byte offsets when a file format or network protocol specifies the exact layout. Match its width and byte order on both read and write. Use `binary.encode` and `binary.decode` for Blit values when you control the format and need to preserve a collection's structure. Keep a named owner for any returned byte array you intend to reuse.

## blit

Effects operate on the active drawing surface. A clip limits later draws, while a blend or projection changes how those draws reach the target. For a multi-pass effect, draw into a canvas and then composite it into a different target. Pop a temporary clip before drawing any HUD or menu that should ignore it.

## camera

A camera maps world positions into a view. Drawing through one and converting pointer coordinates back through it keep rendering and picking in agreement. The logical size and viewport affect the conversion. Draw a screen-space HUD after clearing the active camera.

## canvas

A canvas is a drawing destination that can later become a source in another pass. This lets you cache a background, build a mask or combine scene layers. Select a different target before sampling the canvas. An image you create from its contents has a separate lifetime.

## checked_binary

Checked buffers keep field metadata alongside the bytes. A reader can detect a mismatch in width, type or byte order instead of interpreting the wrong bytes as a number. Use ordinary packed bytes for a protocol whose layout must match an external specification exactly.

## color

A color is a value. A transformed color can tint a sprite or UI element without changing its image data. RGB and alpha channels use 0 through 255, while HSV conversion uses degrees for hue and 0 through 1 for saturation and value. The dictionary returned by `to_hsv` is an owned collection.

## compress

Compression works on packed bytes. Encode your data first if you start with a collection, then decompress before decoding it. Give decompression a size limit when the input comes from outside the game. A byte array returned for later use belongs to the caller.

## core

These functions are in scope without an import. In collection code, the lifetime difference between `get` and `remove` matters. A lookup borrows a managed entry. Removing an owned entry hands cleanup to the caller, while removing a borrowed entry leaves its original owner in charge.

## date

A date makes calendar operations explicit. Use it for a save timestamp, formatting a calendar field or converting between a date and a timestamp. Use `time` to measure a frame or delay a game event, since those operations follow an elapsed-time clock.

## debug

Overlays let you compare what the player sees with what the game is measuring. Draw bounds in the same coordinate space as the object you are inspecting. Use `runtime` for a snapshot you can record and compare between runs.

## dict

A dictionary associates a key with a value. Use `contains` when a missing key and a present key holding `nil` mean different things. Iteration and the arrays returned by `keys` and `values` follow insertion order. Keep the dictionary alive while using managed entries borrowed through `values`.

## draw

Draw calls build the picture on the active target in submission order. The active camera controls how world coordinates reach that target, and earlier drawing can affect later blending. A canvas pass typically selects the canvas, draws its contents and then restores the window target to composite the result.

## easing

An easing function takes normalized progress and returns the progress to use for interpolation. Calculate progress from elapsed time and duration, then apply the curve before mapping it to a position or color. Pick a curve with overshoot only when the property can accept values past the endpoints.

## enum

An enum names the values of a distinct type. It is useful for modes and states that would otherwise share bare integers. Convert input into that type at the boundary, such as when reading a save. Only values defined by that enum are valid members.

## font

A font supplies glyphs and metrics. Use matching layout options for measurement and drawing, especially when wrapping a translated paragraph. Retain the font handle while a draw may need it. Even the handle from `font.default()` has its own lifetime.

## fs

Whole-file calls suit small settings and assets. Streams let you pull part of a file, maintain a byte position and choose when to flush writes. An open stream and the packed arrays read from it have separate owners. Understand the destination's write mode before changing an existing save.

## geometry

Geometry queries operate on coordinates and shapes you supply. They can answer whether a click hits a button or whether a position is inside a polygon without creating a physics world. Convert screen positions before testing them against world-space geometry.

## grid

Grid helpers describe cells, neighbors and lines without storing obstacles. Use them to enumerate possible moves or translate a board coordinate. Use `pathfinding` when the answer depends on blocked cells or travel cost. Some grid queries accept a caller-owned output array to reuse its storage.

## http

An HTTP request has a lifetime that can span multiple frames. Poll its handle while the game continues updating and distinguish a pending request from a finished response. Check the returned status before reading the body as game data. Release the response collection and request handle when their jobs are done.

## image

An image handle provides pixels for drawing or editing. Loads can share cached backing, while editing one handle leaves independent loads alone. An image slice can refer to a region without requiring the original handle to stay open. Free each owned handle when its last user has finished.

## input

Held state answers whether movement should continue. A press edge answers whether a control became active, and `consume_press` lets one consumer claim that press. Named actions let the game make those decisions independently of the bound keyboard or gamepad control.

## json

JSON is useful for settings and data exchanged with other programs. It represents scalar values and collections, so validate the shape and fields of a parsed file before treating it as a save. The caller owns the returned array or dictionary when parsing produces a collection.

## locale

A locale catalog keeps message keys separate from their translated text. Plural selection uses the language and count, so code can pass a quantity without choosing an English singular or plural. Measure the translated result before drawing it into a fixed space. This module requires locale support in the SDK.

## math

Choose the operation by what should happen at a boundary. Clamp stops a value at the nearest limit, wrap continues it from the opposite end, and remap converts between two intervals. For motion between two endpoints, pair an interpolation with an easing curve if speed should change over time.

## monitor

Monitor information describes the displays currently available to the game. A display change can make an earlier choice invalid. Recheck availability when restoring settings, and check whether the window accepts a requested move or mode. Inspection arrays and dictionaries are snapshots owned by the caller.

## net

An ENet host drives connections and delivers events when serviced. A peer identifies one connection and expires on disconnect. Keep servicing the host while waiting for work from the other end. Copy data you need to keep when the API returns it as a borrow, and free the owned host at the end of the session.

## ninepatch

A ninepatch describes which parts of a texture form the corners, edges and center of a scalable panel. It stores the layout and fill policies as a value. Supply the matching art at draw time and use the fill options from `patch` to decide what repeats or stretches.

## noise

Noise samples nearby positions coherently, which makes it useful for terrain and texture variation. With a fixed seed, changing the distance between samples changes the size of the visible features. Sample individual values for gameplay or build an image when you need to draw the field repeatedly.

## particles

An emitter owns a bounded set of live particles. A burst spawns effects at an event, while a trail follows a changing source. Expiration can change which live particle occupies a list position. Keep durable gameplay state outside the emitter.

## patch

The fill constants tell a ninepatch how to cover its edges and center, for example by repeating a pattern or stretching it. The border widths still describe the source artwork. Change the fill rule when the same art needs to look different as the destination grows.

## path

Path functions build and inspect names without opening a file. Use them to join the pieces of a resource path, then use a loader or `fs` to check what exists. Project-relative paths keep the reference usable when a player installs the game elsewhere.

## pathfinding

The grid holds blocked cells and terrain costs. A route query can return a list of cells or waypoints in fractional cell coordinates. Use a shared destination for many actors heading to the same place. The search returns a plan, so update the navigation grid when a map edit changes where actors can travel.

## physics

A physics world advances bodies and evaluates their shapes and contacts. Step the world as part of a fixed simulation update when you need consistent timing. Casts report what the world sees now, while contact signals describe interactions during a step. Bodies obtained through a query may be borrows even when the result collection itself is owned.

## random

A seeded sequence repeats when the calls and their order repeat. Convenient shared rolls are useful for moment-to-moment choices. If a reward roll must leave procedural generation unchanged, create a separate generator for that sequence. Choosing a managed array entry borrows it.

## random_generator

Each generator retains its own state, so one system's rolls leave another system's sequence alone. Use a fixed seed and the same call order to replay procedural generation. Release an owned generator when its system no longer needs it.

## rect

A rectangle stores a top-left position and nonnegative size. In screen coordinates its right and bottom edges follow the size. Compare rectangles and points in the same coordinate system, and handle `nil` when two rectangles have no intersection.

## resource

Inspection tells you what is live or loaded now. Preloading starts work before a scene needs to draw or play the result. A batch owns pending work, while a handle taken out of it has its own owner. A watch is for iterating on loose assets during development.

## rpc

Register a handler at the end that will run it. A request expects a result, while a notification leaves the sender with no result to wait for. Keep the ENet host serviced as messages arrive and replies are sent. Design handlers for the values a remote peer is allowed to supply.

## runtime

A statistics call gives you an owned snapshot. Compare snapshots at the same points in two runs, such as before opening a scene and after its cleanup. Release the snapshot itself after reading it, so the measurement does not accumulate its own collections.

## scene

Scenes own instance state. Ordinary imported modules can share state across them. Activity, visibility and input are separate controls, which lets a pause menu leave the world visible while it stops updating. Use `scene.count()` to check how many instances are loaded. To close one of several copies of the same scene, pass its entry from `scene.list()` to `scene.get()`, then pass the returned handle to `scene.remove()`. Free the list when you finish.

## signal

A signal dispatches an event to connected callables. A connection keeps the callable alive. Captured arrays or resources still rely on their original owners. Disconnect in the context that registered the listener when that listener is no longer needed. Awaiting a signal waits for an emission and returns no payload.

## socket

TCP and UDP handles share operations for inspecting the socket itself. A local address tells you where it is bound, while a peer address describes the other end where applicable. Open and exchange data with the transport-specific functions, and release the socket through its owner.

## spatial

A spatial index tracks bounds and IDs. It narrows a search to nearby candidates without owning the corresponding actors. Update the stored bounds when an actor moves, then use the IDs to run any finer test your game needs. Release owned query results after use.

## steam

The optional bridge connects the game to Steam services. Startup depends on the bridge and a usable Steam session. Keep an offline path for the player, and use ticket status to distinguish pending service work from results. Live achievements and lobbies require an authorized application.

## string

A string is a value. Comparing names with optional case handling is useful for commands and labels. The `text` module handles operations such as Unicode case conversion and splitting. A string result and a collection of strings have different cleanup requirements.

## system

System calls expose process arguments, platform information and selected operating-system services. Use the returned availability or status before acting on a request. Native file dialogs take options for the user interaction, while `fs` reads or writes the resulting path.

## tcp

TCP carries an ordered stream of bytes. Individual reads can return part of a message or parts of several messages. Define how your protocol marks a complete message and retain partial bytes until then. Check the sent-byte count before advancing an outgoing buffer.

## test

A Blit test runs a game rule without opening a window. Use assertions to pin down observable behavior, such as the result of resolving a pickup or calculating damage. Give each test its own state or clean up the resources it creates so the suite can run in any order.

## text

Text functions operate on strings. Use the returned value for case conversion or trimming and release arrays created by splitting. For user-facing text, use Unicode-aware operations where applicable and measure the actual string with the font before drawing.

## tile_room

A room handle is a window into one currently loaded room. Its stream controls how long its map and attached room state stay available. Use the room's ID or project data to retain information across unloads, and get a fresh handle when it loads again.

## tilemap

A map brings rendered tiles, imported objects and level metadata into the same coordinate system. The renderer reads the current tiles, while generated physics and navigation data have their own update operations. An edit to a wall can therefore require refreshing both derived systems.

## time

Scaled seconds advance gameplay. Unscaled seconds continue during a game pause, which makes them useful for menu effects. An awaited frame, a timed wait and a timer all use the scheduler. In code that needs consistent movement across frame rates, multiply rates by elapsed time.

## timer

A timer separates scheduling from whatever should happen when it completes. Create one on the clock the task should follow, then start it and connect or wait for completion. Keep the timer alive while work depends on its signal, even when stored in a collection or scene.

## tween

A tween arranges changes in time. Sequential tracks run in order and parallel tracks advance together. A target can have a shorter lifetime than the tween handle, so account for cancellation when its owner leaves. Await a playback run when a later step depends on how it ended.

## udp

UDP preserves datagram boundaries but does not guarantee arrival or order. A stream of movement updates can tolerate loss if a later update supersedes an earlier one. Include the information needed to interpret each packet, and process owned received data before freeing it.

## vec2

A vector keeps a pair of coordinates together for position, velocity or direction. Components use the same units as the operation that consumes them. On Blit's screen, positive y goes down. A vector assignment copies the value, so changing the copy leaves the original where it was.

## window

The operating-system window, physical drawable and logical drawing surface can have different sizes. Use logical coordinates for the game view and convert when you need pointer or monitor coordinates. The automatic frame loop presents after drawing. In a manual loop, the application polls and presents itself.

## ws

A WebSocket is a message connection rather than a fresh HTTP request for each exchange. Pump the connection while the game runs, and distinguish an empty queue from actual message data. Close and release the handle when the screen or system that owns the connection is done.

## xpack

An expansion pack targets a specific game identity and supplies assets or scene entries after launch. Inspect a pack and mount it before resolving its paths. Scene startup data is copied when you add a packed scene, using the same snapshot rules as a scene from the base game.
