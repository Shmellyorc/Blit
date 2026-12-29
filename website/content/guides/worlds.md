## Rigid-body physics

### Drop a ball

Step the world manually. Positive Y points down, so the ball finishes below the origin. Release bodies before their world.

```blit
import physics

w := physics.world(automatic = false)
ball := physics.create(physics.body.DYNAMIC, vec2(0, 0), w)
physics.add_circle(ball, 5)
for i in 10 then physics.update(world = w) end
print(physics.position(ball))
free(ball)
free(w)
```

## Rigid-body physics / World queries

### Pick a lever and check its reach

Use world coordinates for the pointer and the hand. The lever's handle sits 20 pixels left of its body origin. Its nearest edge is only 12 pixels from the hand, so the player can reach it with a 16-pixel grab.

```blit
import physics

w := physics.world(automatic = false)
lever := physics.create(physics.body.STATIC, vec2(80, 40), w)
physics.add_circle(lever, 8, offset = vec2(-20, 0), layer = 2)

cursor := vec2(60, 40)
picked := physics.overlap_point(cursor, w, mask = 2)
assert(count(picked) == 1 and picked[0] == lever)
free(picked)

hand := vec2(40, 40)
hit := physics.nearest(hand, 16, w, mask = 2)
if hit != nil then
    assert(hit.body == lever)
    print(hit.point, hit.distance)
    free(hit)
end
free(lever)
free(w)
```

Use `overlap_point` to inspect all bodies under the pointer. To pick a visible sprite on top of another, apply your own draw order to the matches. Use `nearest` when any reachable target on the chosen layers will do. Keep the search radius close to the player's reach in crowded areas. A miss returns `nil`, and a point already inside the target gives distance zero.

Both results borrow their bodies. Free the array or hit dictionary when finished. Free the lever separately. Pass `sensors = true` to include trigger shapes or `ignore = player` to skip the player's body.

### Find the floor

Cast down and check for a hit. Release the result dictionary separately from the floor it references.

```blit
import physics

w := physics.world(automatic = false)
floor := physics.create(physics.body.STATIC, vec2(0, 80), w)
physics.add_rect(floor, vec2(200, 10))
hit := physics.raycast(vec2(0, 0), vec2(0, 120), w)
if hit != nil then
    print(hit.point)
    free(hit)
end
free(floor)
free(w)
```

## Rigid-body physics / Contact signals

### Listen for a landing

Connect before stepping. The callback runs when the ball first touches the floor.

```blit
import physics

w := physics.world(automatic = false)
floor := physics.create(physics.body.STATIC, vec2(0, 80), w)
physics.add_rect(floor, vec2(200, 10))
ball := physics.create(physics.body.DYNAMIC, vec2(0, 0), w)
physics.add_circle(ball, 5)
fn landed(other : physics_body, sensor : bool)
    if other == ball then print("Landed") end
end
physics.contact_enter(floor).connect(landed)
for i in 90 then physics.update(world = w) end
free(ball)
free(floor)
free(w)
```

## Rigid-body physics / Joints

### Shorten a tether

Connect the ball to a fixed anchor, then request a 40-pixel length. The current distance changes as the simulation advances.

```blit
import physics

w := physics.world(automatic = false)
ball := physics.create(physics.body.DYNAMIC, vec2(0, 0), w)
physics.add_circle(ball, 5)
pin := physics.create(physics.body.STATIC, vec2(60, 0), w)
rope := physics.joint(physics.joint.DISTANCE, pin, ball)
physics.set_joint_length(rope, 40)
for i in 30 then physics.update(world = w) end
print(physics.joint_length(rope))
free(rope)
free(ball)
free(pin)
free(w)
```

## Rigid-body physics / Character motion

### Stop at a platform

Ask for more downward movement than the available space. The returned state tells you whether the character landed.

```blit
import physics

w := physics.world(automatic = false)
floor := physics.create(physics.body.STATIC, vec2(0, 80), w)
physics.add_rect(floor, vec2(200, 10))
hero := physics.create(physics.body.CHARACTER, vec2(0, 0), w)
physics.add_capsule(hero, vec2(0, -6), vec2(0, 6), 5)
result := physics.move_and_slide(hero, vec2(0, 120))
print(result.on_floor)
free(result)
free(hero)
free(floor)
free(w)
```

## Tilemaps

### Convert a cell to pixels

A 16-pixel tile at column 3, row 2 starts at (48, 32). This map needs no asset files.

```blit
import tilemap

map := tilemap.create(10, 6, 16, 16)
cell := vec2(3, 2)
print(tilemap.tile_to_world(map, cell))
free(map)
```

### Follow a shifted layer

Move the mouse over the platform. The marker snaps to each tile's center.
The map is placed at `base` and the platform has its own offset. Pass the
same position and layer to both conversions.

```blit
import draw
import image
import input
import tilemap
import window

window.create(320, 180, "Platform")
base := vec2(24, 54)
board := tilemap.create(10, 4, 24, 16)
track := tilemap.add_layer(board, "Platform", offset = vec2(12.5, 8))
panel := image.create(24, 16, #294662)
for y in 1..15 then
    for x in 1..23 then
        image.set_pixel(panel, x, y, #488daf)
    end
end
tile := tilemap.add_tileset(board, panel)
free(panel)
for y in 4 then
    for x in 10 then
        tilemap.set(board, x, y, tile, layer = track)
    end
end

fn draw()
    draw.clear(#152736)
    tilemap.draw(board, base)
    cell := tilemap.world_to_tile(board, input.mouse_position(),
        position = base, layer = track)
    if tilemap.in_bounds(board, cell) then
        point := tilemap.tile_to_world(board, cell, center = true,
            position = base, layer = track)
        draw.circle(point, 5, #ffdb66)
    end
end

fn exit()
    free(board)
end
```

This example draws without a camera. With an active camera, use
`tilemap.pick(board, input.mouse_position(), position = base, layer = track)`
to include its transform and the layer's parallax when selecting a cell.
Pass the original screen point directly. A separate conversion with
`camera.screen_to_world` can round an exact vertex into the next cell.
For a map-derived path, add `pathfinding.origin(grid)` to each grid cell
before calling `tilemap.tile_to_world`.

## Tilemaps / Editing maps

### Paint a cell

This map starts with a layer called Ground. Add a tileset, paint a cell using a `vec2`, and read the tile ID back. Cell coordinates start at zero. Tint colors the whole layer when drawn.

```blit
import tilemap
import image

map := tilemap.create(8, 8, 16, 16)
tile := image.create(16, 16, #1488ff)
id := tilemap.add_tileset(map, tile)
cell := vec2(2, 3)
tilemap.set(map, cell, id, "Ground")
tilemap.set_layer(map, "Ground", tint = #d0d0d0)
print(tilemap.get(map, cell, "Ground"))
free(map)
free(tile)
```

### Light a tiled floor

The tiles have transparent gutters and bevels on their left and right edges.
A quarter turn rotates both the artwork and the direction of the bevels.
As the lamp moves, neighboring tiles catch the light at different angles.

Save the first ID from `tilemap.add_tileset` and use it to attach the normal
sheet. Match the artwork's dimensions and layout. Blit uses the artwork's
alpha, so the normal sheet can be opaque. The map keeps the pixels after
you free both images. Call `tilemap.set_normals(floor, first)` to go back
to flat tiles.

This floor never moves, so draw the color and normal canvases once. For a
moving camera, animated tiles or edits, redraw both with the same camera
and layer selection before calculating the light. The opaque flat clear
keeps light on the background between tiles.

```blit
import blit
import canvas
import draw
import image
import math
import tilemap
import window

window.create(320, 192, "Copper floor")
floor := tilemap.create(20, 12, 16, 16)
tile := image.create(16, 16, #00000000)
skin := image.create(16, 16, #8080ff)
for y in 1..15 then
    for x in 1..15 then
        image.set_pixel(tile, x, y, #ed9965)
        if x <= 3 then
            image.set_pixel(skin, x, y, #2680da)
        else if x >= 13 then
            image.set_pixel(skin, x, y, #da80da)
        end
    end
end
first := tilemap.add_tileset(floor, tile)
tilemap.set_normals(floor, first, skin)
free(tile)
free(skin)
for y in 12 then
    for x in 20 then
        tilemap.set(floor, x, y, first, rotation = 90 * ((x + y) % 2))
    end
end

world := canvas.create(320, 192, canvas.resolution.FIXED)
normals := canvas.create(320, 192, canvas.resolution.FIXED)
lights := canvas.create(320, 192, canvas.resolution.FIXED)
draw.target(world)
draw.clear(#253042)
tilemap.draw(floor)
draw.target(normals)
draw.clear(#8080ff)
tilemap.draw_normals(floor)
draw.target(nil)

seconds := 0.0
fn update(dt : number)
    seconds += dt
end

fn draw()
    lamp := vec2(160 + 96 * math.cos(seconds), 96 + 52 * math.sin(seconds))
    draw.target(lights)
    draw.clear(#383344)
    blit.blend(blit.blend_mode.SCREEN)
    blit.light(lamp, 130, #fff1cc, intensity = 2, normals = normals, height = 38)
    blit.blend(blit.blend_mode.ALPHA)
    draw.target(nil)
    blit.lightmap(world, lights, rect(0, 0, 320, 192))
end

fn exit()
    free(lights)
    free(normals)
    free(world)
    free(floor)
end
```

## Tilemaps / Map imports

### Inspect a level

Extract the [Arena project](/source/actors.zip) and save this script beside the `maps` folder. The first pair of numbers tells you how many cells fit across and down the level. The second pair gives you the size of the same level in pixels.

```blit
import tilemap

map := tilemap.load("maps/game.ldtk", level = "Arena")
print(tilemap.size(map))
print(tilemap.pixel_size(map))
free(map)
```

### Place an unused Tiled image

Suppose `maps/dock.tmj` has a Tiled image collection named Singles.
Its two images have local IDs 2 and 7. The lantern is number 7, even if
it is the second image in the list. Add that local ID to the collection's
`first_gid` to look it up before placing a lantern on the map.

```blit
import tilemap

map := tilemap.load("maps/dock.tmj")
info := tilemap.info(map)
for tileset in info.tilesets then
    if tileset.name == "Singles" then
        lantern := tilemap.from_gid(map, tileset.first_gid + 7)
        if lantern != nil then
            tilemap.set(map, 3, 0, lantern, flip_x = true)
        end
    end
end
free(info)
free(map)
```

The lookup returns a Blit tile ID for this map or `nil` for a missing
image. A global ID of zero means an empty cell. If you read a packed
Tiled value, the lookup ignores its transform flags. Set flips or rotation
when painting the cell. An individual image ID also works as the first
tile for `tilemap.set_normals`.

## Tilemaps / Level metadata

Read the level identifier and its cell size from the Arena project. The returned snapshot belongs to the caller.

```blit
import tilemap

map := tilemap.load("maps/game.ldtk", level = "Arena")
info := tilemap.info(map)
print(info.identifier, info.cell_size)
free(info)
free(map)
```

## Tilemaps / Level backgrounds

### Read the background color

Check the imported color before deciding whether to draw your own backdrop.

```blit
import tilemap

map := tilemap.load("maps/game.ldtk", level = "Arena")
print(tilemap.background_color(map))
free(map)
```

## Tilemaps / Multi-level worlds

### List the levels

Read the world index without having to draw each map.

```blit
import tilemap

world := tilemap.load_world("maps/game.ldtk")
levels := tilemap.world_levels(world)
for level in levels then print(level.id) end
free(levels)
free(world)
```

## Tilemaps / Room streaming

### Keep room state until you leave

The stream owns each loaded room. Store room-specific entities, collision
and other resources in its data dictionary. Keep the persistent player,
HUD and camera outside the stream.

This example uses the Arena project and its `maps/game.ldtk` file. Load
a room twice to confirm its state persists, then unload it and check that
the stream no longer has that room.

```blit
import tilemap

world := tilemap.load_world("maps/game.ldtk")
stream := tilemap.room_stream(world)
room := tilemap.load_room(stream, "Arena")
room.data.visits = 1
same := tilemap.load_room(stream, room.index)
assert(same.data.visits == 1)
assert(tilemap.unload_room(stream, room.index))
assert(tilemap.loaded_room(stream, "Arena") == nil)
free(stream)
free(world)
```

Call `tilemap.load_adjacent` to prepare the resolved neighbors when the
player approaches a transition. The returned array is an owned snapshot of
borrowed rooms. Free the array after use. Room references become invalid
once their owners are unloaded.

[Switchback Mine](/examples/mine-main/) demonstrates a persistent player
that moves between two rooms. Each room owns its collision and entity data.

### Transfer ownership between rooms

Keep the same Arena assets. This example assigns imported actors to the
room, then removes one before the room unloads. Removing an owned entry
transfers ownership to its caller. The remaining actors and map belong to
the old room. Release the transferred actor after the persistent game no
longer needs it, and free the stream before its world catalog.

```blit
import tilemap

world := tilemap.load_world("maps/game.ldtk")
stream := tilemap.room_stream(world)
room := tilemap.load_room(stream, "Arena")
room.data.entities = tilemap.entities(room.map, "Actors")
companion := remove(room.data.entities, 0)
tilemap.unload_room(stream, room.index)
print(companion.identifier)
free(companion)
free(stream)
free(world)
```

### Prepare adjacent rooms

## Tilemaps / Imported entities

### Read an LDtk enum field

An LDtk array of enum values appears in `entity.fields` as an array of
member names. This example supplies the same field shape as
`tilemap.entities()` so you can run it on its own. Each conversion returns
a value of `ore_type`.

```blit
ore_type := enum { Dirt = 43 Copper = 2 Gold = -8 }
entity := { fields := { Type := ["Copper", "Gold"] } }
for name in entity.fields.Type then
    ore := convert(name, ore_type)
    print(ore)
end
free(entity)
```

## Tilemaps / Entity factories

### Create a physics actor with map context

Pass the map and physics world as additional factory arguments. The map and
world stay alive until the actor and registry have been released. This example
supplies the identifier and position that a loaded map would normally provide.

```blit
import physics
import tilemap

map := tilemap.create(8, 8, 16, 16, automatic = false)
world := physics.world(automatic = false)
registry : dict[string, fn] = {}
entity := { identifier := "Player", position := vec2(32, 48) }

fn create_player(entity : dict, source : tilemap, space : physics_world) -> physics_body
    assert(tilemap.tile_size(source) == vec2(16, 16))
    return physics.create(physics.body.DYNAMIC, entity.position, space)
end

tilemap.register_entity(registry, "Player", create_player, [map, world])

body : physics_body = tilemap.instantiate(registry, entity)
assert((physics.position(body) - entity.position).length() < 0.001)
free(body)
free(registry)
free(entity)
free(world)
free(map)
```

## Pathfinding

### Walk around a wall

The middle cell is blocked. Inspect the returned path to see which side the route takes.

```blit
import pathfinding

board := pathfinding.grid(5, 3)
pathfinding.block(board, vec2(2, 1))
route := pathfinding.find(board, vec2(0, 1), end = vec2(4, 1))
print(route)
free(route)
free(board)
```

### Make mud expensive

A weight of 10 discourages crossing a cell while keeping it available if every other path closes.

```blit
import pathfinding

board := pathfinding.grid(5, 3)
pathfinding.set_weight(board, vec2(2, 1), 10)
route := pathfinding.find(board, vec2(0, 1), vec2(4, 1))
print(route)
free(route)
free(board)
```

### Guide a group through a gate

Three walkers share an exit. The wall blocks every route until the gate opens.
Ask for one step per turn and let a walker wait if its route closes.
At the exit, `next_step` returns the exit itself. Walkers may share cells.

```blit
import pathfinding as nav
board := nav.grid(6, 3)
goal := vec2(5, 1)
walkers := [vec2(0, 0), vec2(0, 1), vec2(0, 2)]
nav.block_many(board, rect(2, 0, 1, 3))
assert(nav.next_step(board, walkers[0], goal) == nil)
nav.block(board, vec2(2, 1), false)
for turn in 6 then
    for i in count(walkers) then
        step_to := nav.next_step(end = goal, grid = board, start = walkers[i])
        if step_to != nil then walkers[i] = step_to end
    end
end
for cell in walkers then assert(cell == goal) end
print(walkers)
free(walkers)
free(board)
```

Walkers with the same destination share a search. The grid refreshes it
after an edit. Each step is a value you can keep. For separate trips to
different destinations, use `find_into` to reuse a route array.

### Follow a route from an exact position

A scout stands near the lower edge of a cell. The cell below is a wall.
The smoothed route connects two cell centers. If the scout heads straight
to the second center, the shortcut crosses that wall.

```blit
import image
import pathfinding as nav
import tilemap as tiles

map := tiles.create(3, 2, 16, 16)
sheet := image.create(16, 16, #ffffff)
tiles.add_tileset(map, sheet)
free(sheet)
tiles.set(map, 0, 1, 1)
tiles.set_collision(map, 1)
grid := tiles.build_navigation(map, diagonals = true)
actor := vec2(2, 15)
goal := vec2(42, 26)
route := nav.find(grid, tiles.world_to_tile(map, actor), end = tiles.world_to_tile(map, goal), smooth = true)
assert(count(route) == 2)
a := tiles.tile_to_world(map, route[0], center = true)
b := tiles.tile_to_world(map, route[1], center = true)
assert(tiles.raycast(map, a, b) == nil)
assert(tiles.raycast(map, actor, a) == nil and tiles.raycast(map, b, goal) == nil)
hit := tiles.raycast(map, actor, b)
assert(hit != nil and hit.cell == vec2(0, 1))
offset := vec2(0.5, 0.5) + nav.origin(grid)
position := actor / 16 - offset
destination := goal / 16 - offset
radius := 0.8 / 16
assert(not nav.line_clear(grid, position, route[1], radius))
assert(nav.line_clear(grid, position, route[0], radius))
assert(nav.line_clear(grid, route[0], route[1], radius))
assert(nav.line_clear(grid, route[1], destination, radius))
print("Safe route", actor, a, b, goal)
free(hit)
free(route)
free(grid)
free(map)
```

Move the scout from `actor` to `a`, then to `b` and finally to `goal`.
The ray checks the actual tile collision shapes for a point. The grid
check treats each blocked cell as a solid square and allows room for the
scout's 0.8 pixel radius. On this orthogonal map, divide by 16 pixels per
cell and shift by half a cell so the first center is at zero. Subtract
the grid origin for a regional map.

In a game, handle an empty route before indexing it. Test each proposed
move from the actual position, especially after a door closes. A disc
that touches a wall or the grid boundary fails the check. If a shortcut
fails, try a closer waypoint. If no step fits, stop or plan a wider route.
Grid searches still use cell centers and take no character radius.

### Steer a boat through an open gate

A boat has to reach a dock on the other side of a sea wall. Try the
direct crossing first. If the wall gets in the way, ask for the full
cell route and test up to eight upcoming stops at a time. Keep the
farthest stop the boat can safely reach in one straight move.

```blit
import pathfinding as nav
import math

fn cell(p : vec2) -> vec2
    return vec2(math.floor(p.x + 0.5), math.floor(p.y + 0.5))
end

fn plan(board : path_grid, start : vec2, goal : vec2, radius : float) -> array[vec2]
    moves : array[vec2] = []
    if nav.line_clear(board, start, goal, radius) then
        add(moves, goal)
        return moves
    end
    if not nav.line_clear(board, start, start, radius) or not nav.line_clear(board, goal, goal, radius) then
        return moves
    end
    route := nav.find(board, cell(start), cell(goal))
    defer free(route)
    if count(route) == 0 then return moves end
    if route[count(route) - 1] != goal then add(route, goal) end
    position := start
    first := 0
    for first < count(route) then
        last := first + 8
        if last > count(route) then last = count(route) end
        chosen := -1
        for i in reverse first..last then
            if nav.line_clear(board, position, route[i], radius) then
                chosen = i
                break
            end
        end
        if chosen < 0 then
            clear(moves)
            break
        end
        position = route[chosen]
        add(moves, position)
        first = chosen + 1
    end
    return moves
end

board := nav.grid(9, 6, diagonals = true)
nav.block_many(board, rect(4, 0, 1, 6))
start := vec2(0.25, 0.125)
goal := vec2(7.75, 1.25)
radius := 0.3
moves := plan(board, start, goal, radius)
assert(count(moves) == 0)
free(moves)

nav.block(board, vec2(4, 4), false)
moves = plan(board, start, goal, radius)
assert(count(moves) > 1)
position := start
for point in moves then
    assert(nav.line_clear(board, position, point, radius))
    print("Move to", point)
    position = point
end
assert(position == goal)
free(moves)
free(board)
```

With the gate shut, the empty array tells the boat to wait. Once it opens,
the boat heads for (3, 4), passes through the gate to (5, 4) and sails
to the exact dock position. The caller owns the list of stops. The helper
releases its temporary cell route on return.

This example assumes equal travel costs, free movement, strict corners and
a boat narrower than one cell. A wider boat may need a different route
even when the center of a cell is reachable. If the gate can close while
the boat is moving, check the next leg again before sailing.

## Geometry

### Hit-test a button

The pointer is inside the button, so the test returns true.

```blit
import geometry

button := rect(20, 20, 80, 32)
print(geometry.point_in_rect(vec2(24, 30), button))
```

### Check a pickup radius

The point (3, 4) lies exactly five units from the origin. The boundary counts as a hit.

```blit
import geometry

at := vec2(3, 4)
print(geometry.point_in_circle(at, vec2(0, 0), 5))
```

### Compare two boxes

Move the second box beyond x = 16 to separate the two shapes.

```blit
import geometry

a := rect(0, 0, 16, 16)
b := rect(12, 4, 16, 16)
print(geometry.rects_intersect(a, b))
```

## Spatial indexing

### Find nearby items

Insert item 7 and search a region that covers it. The query returns an owned array of IDs.

```blit
import spatial

index := spatial.create()
spatial.insert(index, 7, rect(0, 0, 8, 8))
near := spatial.query(index, rect(0, 0, 16, 16))
print(near)
free(near)
free(index)
```

### Move an item

Update its bounds before the next query. The old region is now empty.

```blit
import spatial

index := spatial.create()
spatial.insert(index, 7, rect(0, 0, 8, 8))
spatial.update(index, 7, rect(90, 0, 8, 8))
hits := spatial.query(index, rect(0, 0, 16, 16))
print(count(hits))
free(hits)
free(index)
```

### Remove an item

Removing an existing ID succeeds once. A second removal returns false.

```blit
import spatial

index := spatial.create()
spatial.insert(index, 7, rect(0, 0, 8, 8))
print(spatial.remove(index, 7))
print(spatial.remove(index, 7))
free(index)
```

## Grid

### Trace a row

The returned line includes both endpoints, so this prints four cells.

```blit
import grid

cells := grid.line(vec2(0, 2), vec2(3, 2))
print(cells)
free(cells)
```

### Include diagonals

Choose all eight neighbors for a square grid that allows diagonal moves.

```blit
import grid

cells := grid.neighbors(vec2(3, 3), grid.connectivity.ALL)
print(count(cells))
free(cells)
```

### Reuse a selection

Pass the same output array to replace a circular selection with a ring.

```blit
import grid

at := vec2(4, 4)
cells := grid.circle(at, 2)
print(count(cells))
grid.ring(at, 1, 2, output = cells)
print(count(cells))
free(cells)
```
