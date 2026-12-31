## Rigid-body physics

### Drop a ball

A dynamic body reacts to gravity, and its circle defines the area that
could collide with another body. This example advances the world by a
fixed number of steps with automatic stepping disabled. That makes a
repeatable test possible without opening a window.

Positive Y points down in this world, so the ball finishes below the
origin. The body belongs to the world while it simulates. Free the body
handle before releasing the world in this example.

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

### Build a ramp from vertices

Use one outline for the ramp and a placement check. The physics body
copies the vertices, so the ray still hits the slope after you free
the outline. The chain and the small triangle use temporary arrays
that Blit releases after each call.

```blit
import geometry
import physics

w := physics.world(automatic = false)
ramp := physics.create(physics.body.STATIC, vec2(0, 0), w)
slope := [vec2(0, 40), vec2(80, 0), vec2(80, 40)]
physics.add_polygon(ramp, slope)
physics.add_chain(ramp, [vec2(80, 0), vec2(160, 0)])
assert(geometry.point_in_polygon(vec2(60, 20), slope))
assert(geometry.polygons_intersect(slope,
        [vec2(40, 16), vec2(48, 24), vec2(32, 24)]))
free(slope)

hit := physics.raycast(vec2(60, -10), vec2(60, 50), w)
assert(hit.body == ramp)
free(hit)
free(ramp)
free(w)
```

## Rigid-body physics / World queries

### Cast back from a wall

A cast sweeps the circle over a proposed movement. The hit fraction is
how far along that movement the first contact occurs. Moving by that
fraction puts the circle at the wall, so another cast can begin while
the circle is still touching it.

For the return trip, `ignore_initial` skips the starting contact and can
find the opposite wall, even when both shapes belong to the same body.

```blit
import physics

w := physics.world(automatic = false)
walls := physics.create(physics.body.STATIC, vec2.ZERO, w)
physics.add_rect(walls, vec2(20, 40))
physics.add_rect(walls, vec2(20, 40), offset = vec2(160, 0))
center := vec2(80, 0)
motion := vec2(160, 0)
hit := physics.cast_circle(center, 5, motion, w)
center += motion * hit.fraction
free(hit)
back := physics.cast_circle(center, 5, -motion, w, ignore_initial = true)
assert(back.body == walls and back.fraction > 0 and back.normal.x > 0)
free(back)
free(walls)
free(w)
```

The default keeps initial hits. Their normal can be zero, so check the
normal before reflecting a velocity. Use `ignore_initial` only when you
want to pass over all starting contacts, including overlaps. Use
`physics.overlap_circle` to check whether the ball starts inside a wall.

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
for y in 1 .. 15 then
    for x in 1 .. 23 then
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

### Open two gates without changing the road

A cart has to pass two gates on a straight road. The road has a muddy
patch that costs five movement points to cross. The game sets this cost
on the pathfinding grid, so rebuilding the whole grid would erase it.

The map changes as soon as you clear a tile. Update the grid and the
physics walls before the cart moves. Here the gates are in different
chunks, so each needs its own collision update.

```blit
import image
import pathfinding as nav
import physics
import tilemap

map := tilemap.create(96, 1, 16, 16)
sheet := image.create(16, 16, #ba6342)
gate := tilemap.add_tileset(map, sheet)
free(sheet)
tilemap.set_collision(map, gate)
gates := [vec2(8, 0), vec2(80, 0)]
for cell in gates then tilemap.set(map, cell, gate) end

world := physics.world(automatic = false)
walls := tilemap.build_collision(map, "Ground", world)
grid := tilemap.build_navigation(map)
mud := vec2(48, 0)
nav.set_weight(grid, mud, 5)
goal := vec2(95, 0)
assert(nav.cost(grid, vec2.ZERO, goal) == nil)

for cell in gates then
    tilemap.set(map, cell, 0)
    tilemap.update_navigation(grid, map, region = rect(cell.x, cell.y, 1, 1))
    tilemap.update_collision(walls, cell = cell)
end

assert(nav.weight(grid, mud) == 5)
print(nav.cost(grid, vec2.ZERO, goal))
free(gates)
free(grid)
free(walls)
free(world)
free(map)
```

The trip costs 99 points for 95 steps, including four extra points for
the mud. A single rectangle around both gates would also refresh the
muddy cell and drop the cost to 95.

For a row of adjacent gates, refresh one rectangle covering the row.
Call `tilemap.update_collision` once per affected 32×32 chunk. Keep the
map and physics world alive until you free the walls.

### Raise every bridge of one kind

Editing a tile definition leaves the placements in place, so
`tilemap.dirty_region` has no changed cells to report. Pass the bridge
ID to `tilemap.update_navigation` to find both crossings and keep the
hand-painted cost of the mud between them.

```blit
import image
import pathfinding as nav
import tilemap

map := tilemap.create(96, 1, 16, 16)
sheet := image.create(16, 16, #ba6342)
bridge := tilemap.add_tileset(map, sheet)
free(sheet)
tilemap.set(map, 8, 0, bridge)
tilemap.set(map, 80, 0, bridge, flip_x = true)
rules := [{ layer := "Ground", block := tilemap.navigation_block.SOLID, cost_field := "toll" }]
grid := tilemap.build_navigation(map, rules)
mud := vec2(48, 0)
nav.set_weight(grid, mud, 9)
goal := vec2(95, 0)

tilemap.set_collision(map, bridge)
tilemap.update_navigation(grid, map, rules, tile = bridge)
assert(nav.cost(grid, vec2.ZERO, goal) == nil)

tilemap.set_collision(map, bridge, nil)
tilemap.set_properties(map, { toll := 4 }, tile = bridge)
tilemap.update_navigation(grid, map, rules, tile = bridge)
assert(nav.weight(grid, mud) == 9)
assert(nav.cost(grid, vec2.ZERO, goal) == 109)
free(grid)
free(rules)
free(map)
```

A match on any rule layer refreshes the entire cell, including rules on
other layers. Omit the rules to check collision shapes on every layer.
Use a positive placed ID, even if the artwork is animated. Pass `region`
to limit the scan. If a bridge was removed, refresh its cell without the
filter because the bridge ID is gone.

### Check a guard’s view past a slope

The guard looks across the empty corner of a slope at a runner behind
a thin shutter. Move the endpoints into map coordinates once. Opening
the shutter changes the answer immediately, without a physics world or
a refresh call.

```blit
import image
import tilemap

map := tilemap.create(9, 6, 16, 16)
sheet := image.create(32, 16, #7997a8)
slope := tilemap.add_tileset(map, sheet)
free(sheet)
door := slope + 1
tilemap.set_collision(map, slope, [vec2(0, 1), vec2(1, 1), vec2(1, 0)])
tilemap.set_collision(map, door, rect(0.4765625, 0, 0.046875, 1))
tilemap.set(map, 3, 2, slope)
tilemap.set(map, 5, 1, door)

position := vec2(40, 20)
guard := vec2(48, 72)
runner := vec2(160, 30)
a := guard - position
b := runner - position
assert(not tilemap.line_clear(map, a, b, layer = "Ground"))
tilemap.set(map, 5, 1, 0)
assert(tilemap.line_clear(map, a, b))
free(map)
```

Use `tilemap.line_clear` when the guard needs a yes or no answer.
Touching an edge counts as blocked. If a tile contains only artwork,
the guard can see through it.

### Find the first obstacle in a physics world

A runner is hiding behind a sliding door. The guard’s sight line
crosses the empty corner of a sloped tile before it reaches the door.
Use `tilemap.raycast` to find the first occupied **cell**. Use
`physics.raycast` on the generated walls to find the first **shape**
that blocks the view.

This example builds the walls once and refreshes the door’s chunk
when the door opens. The guard can then see the runner. The world
contains only the obstacles, so the guard cannot hit its own body.

```blit
import image
import physics
import tilemap

map := tilemap.create(9, 6, 16, 16)
sheet := image.create(32, 16, #7997a8)
slope := tilemap.add_tileset(map, sheet)
free(sheet)
door := slope + 1
tilemap.set_collision(map, slope, [vec2(0, 1), vec2(1, 1), vec2(1, 0)])
tilemap.set_collision(map, door, rect(0.375, 0, 0.25, 1))
tilemap.set(map, 3, 2, slope)
tilemap.set(map, 5, 1, door)

guard := vec2(8, 52)
runner := vec2(120, 10)
cell := tilemap.raycast(map, guard, runner)
assert(cell.cell == vec2(3, 2))
free(cell)

world := physics.world(automatic = false)
walls := tilemap.build_collision(map, "Ground", world)
hit := physics.raycast(guard, runner, world)
assert(hit != nil and hit.point.x > 80)
free(hit)

tilemap.set(map, 5, 1, 0)
tilemap.update_collision(walls, cell = vec2(5, 1))
assert(physics.raycast(guard, runner, world) == nil)
free(walls)
free(world)
free(map)
```

In a shared world, put obstacles on a collision layer and pass its
bit to `physics.raycast` as `mask`. Free each hit before rebuilding
the walls. The body in the result belongs to the collision group.

For thin shutters, check that the shape is large enough at your world’s
`pixels_per_meter` scale. A series of point checks can skip a narrow
gap or wall between samples. A navigation grid can also block an entire
cell even when the guard can see over its slope.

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
for y in 1 .. 15 then
    for x in 1 .. 15 then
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
fn update(delta : number)
    seconds += delta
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

When a level fails to load, check the filename in the error. If a map uses
an external tileset, a bad tile definition can point to `terrain.tsj` and
a damaged sheet can point to `tiles.png`. Blit 0.4 includes that filename
in the message you receive in `catch` too. If you compare error strings,
allow for the path before the reason. Very long paths start with `...`.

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
            print(tilemap.get(map, 3, 0) == lantern)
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
ore_type := enum {
    Dirt = 43
    Copper = 2
    Gold = - 8
}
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
Pass the same radius to the grid search to plan around narrow gaps.

### Steer a boat through an open gate

A skiff fits through a narrow gate in the sea wall. The ferry has to
wait for a wider passage. Both boats start between cell centers. Rounding
the ferry’s start to (1, 2) or the dock to (8, 2) would put its hull
against the shore. Pass the exact positions to `route` so it can choose
safe connections at both ends.

```blit
import pathfinding as nav

board := nav.grid(10, 9)
nav.block_many(board, rect(4, 0, 1, 9))
nav.block(board, vec2(4, 2), false)
nav.block_many(board, [vec2(0, 2), vec2(9, 2)])
start := vec2(1.4, 2)
dock := vec2(7.6, 2)
radius := 0.65

skiff := nav.route(board, start, dock, radius = 0.3)
assert(count(skiff) == 2)
free(skiff)
stops := nav.route(board, start, dock, radius)
assert(count(stops) == 0)
free(stops)

nav.block_many(board, rect(4, 5, 1, 3), false)
stops = nav.route(board, start, dock, radius)
assert(count(stops) > 2 and stops[0] == start)
for i in 1 .. count(stops) then
    assert(nav.line_clear(board, stops[i - 1], stops[i], radius))
    print("Move to", stops[i])
end
assert(stops[count(stops) - 1] == dock)
free(stops)
free(board)
```

The first waypoint is the boat’s current position. Start sailing toward
index 1. A single point means you are already there. An empty array means
no route was found. Free the array in each case.

If a gate closes, check the next leg with `line_clear` from the boat’s
current position. When the way is blocked, stop and call `route` again.
Changes to the grid leave the old array intact.

### Avoid a slow crossing

A straight line can be safe and still take longer than a detour. Set the
mud tile’s weight to 10 to make each unit traveled through it cost ten
times as much as dry ground.

```blit
import pathfinding as nav

board := nav.grid(7, 5)
nav.set_weight(board, vec2(3, 2), 10)
start := vec2(0.25, 2)
goal := vec2(5.75, 2)
assert(nav.line_clear(board, start, goal))
points := nav.route(board, start, goal)
assert(count(points) > 2)
print(points)
free(points)
free(board)
```

The boat makes one turn around the mud. On weighted terrain, `route` skips
a turn only when the shortcut is clear and costs less. Follow the points
in order. Skipping the last turn yourself would take the boat through the
mud even though `line_clear` returns true.

Weights guide the route. Your movement code still sets the actual speed.
If you slow down in mud, check the cell under the boat as it moves. A
single leg can cross several tiles between waypoints.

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
