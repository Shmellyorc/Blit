# Beacon Crossing

Use the arrow keys to reach the gold beacon. The walkers and guard occupy
cells as they patrol. Escape closes the game.

Use a development build of Blit that supports receiver declarations before
`fn`, such as `export (hero : player) fn update(delta : number) -> void`.
Run from this directory.

```sh
blit main.bl
blit build
```

`grid.bl` declares the shared fields and the movement request signal. Each
type in `actors.bl` includes those fields with `using` and defines its own
`update` and `draw` methods. The game owns all entities in one dictionary
keyed by unique IDs. Its movement handler checks walls and occupancy before
updating the original entity. The same loops update and draw every type.

The source and published game accept `--smoke`. This opens a hidden window,
checks movement and collision, reads pixels from each entity's draw method,
then removes and frees an entity.

```sh
blit --virtual-time main.bl -- --smoke
```
