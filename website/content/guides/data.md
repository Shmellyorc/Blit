## Resource conventions

### Create and release

The script owns the image returned by `create`. Query it while it is alive and release it after the last use.

```blit
import image

tile := image.create(16, 16, #1488ff)
print(image.size(tile))
free(tile)
```

Repeated loads of the same image, decoded sound, or font can share their underlying data. Release each returned handle after its last use. Blit manages how long it keeps unused data, and edits to one image handle stay local to that handle.

### Load one sprite independently in two places

You can load the same project image for different actors. Blit can reuse its
decoded data while each caller owns an independent image handle. Edits to
one handle stay local. You still free every handle after its final use.

This sample creates its own image file in the project before loading it.

```blit
import image

original := image.create(8, 8, #1488ff)
image.save(original, "tile.png")
free(original)

first := image.load("tile.png")
second := image.load("tile.png")
image.set_pixel(first, 0, 0, #ff912d)
assert(image.get_pixel(second, 0, 0) == #1488ff)

free(first)
free(second)
```

The same resource cache can share decoded sounds and fonts internally.
It manages unused data itself. Keep the handles needed by your game and
release them when the owning state is finished.

A single owning image binding can also serve every actor that borrows it.
Keep that binding in a shared module and free it in the module's `exit()`.
Entities can store a borrowed reference, and freeing an entity leaves the
shared image available to the others.

```blit
import image

atlas := image.create(8, 8, #1488ff)
fn make_food(sprite : image) -> dict
    return {sprite := sprite}
end

foods := [make_food(atlas), make_food(atlas)]
first := remove(foods, 0)
free(first)
assert(image.size(foods[0].sprite) == vec2(8, 8))
free(foods)
free(atlas)
```

### Handle an unreadable asset

In 0.4, `image.load()`, `font.load()` and `font.create()` include the asset
path in decode errors, including for mounted files. A spacing error still
describes the font settings. If a game compares a caught
message with an exact string from an older SDK, update that comparison.
The decoder reason stays the same. A fallback can use the full message
for troubleshooting without parsing it.

```blit
import image

fn load_icon(path : string) -> image
    try
        return image.load(path)
    catch message
        print(message)
        return image.create(16, 16, #ff0088)
    end
end

icon := load_icon("icons/heart.png")
free(icon)
```

### Handle a missing file

A missing path returns nil. Only a successful query produces a dictionary to release.

```blit
import fs

info := fs.info("save.bls")
if info == nil then
    print("New game")
else
    print(info.size)
    free(info)
end
```

### Borrow a stored image

The dictionary owns its image. Use the borrowed image while the dictionary
is alive, then free the dictionary.

```blit
import image

sprites := {marker := image.create(8, 8, #e8d067)}
print(image.size(sprites.marker))
free(sprites)
```

## Resource inspection

### Check the dimensions

An inspection snapshot can be released without destroying the original image.

```blit
import image
import resource

art := image.create(32, 16, #ff6237)
info := resource.info(art)
print(info.kind, info.size)
free(info)
print(resource.valid(art))
free(art)
```

## Resource inspection / Asset preloading

### Load sounds for two players

Save [coin.wav](/assets/coin.wav) beside the script. Both players request
the same sound, so the batch decodes it once. Each player gets a handle
they can free independently. The optional victory sound can be absent.

```blit
import resource
import audio
import time

batch := resource.preload(sounds = ["coin.wav", "coin.wav", "victory.wav"])
for then
    info := resource.info(batch)
    ready := info.completed == info.total
    free(info)
    if ready then break end
    await time.frame()
end
left := resource.take_preloaded(batch, 0)
right := resource.take_preloaded(batch, 1)
try
    victory := resource.take_preloaded(batch, 2)
    free(victory)
catch message
    print(message)
end
free(batch)
free(left)
print(audio.length(right))
free(right)
```

If the optional file is missing, the message identifies the sound at
index 2 and its path. Images come first in a mixed batch. To abandon a
level change, free the unfinished batch before starting another one.
Keep any handles you already took and free them when you finish using them.

### Revisit a level

Keep a shared background if you already know the next level uses it.
When a level requests the file again, the loader reads its contents before
reusing matching pixels. An updated file can load while the old level still
uses its own image. Missing and corrupt files still report errors.

```blit
import image
import resource
import time

paint := image.create(8, 8, #336699)
image.save(paint, "harbor.png")
free(paint)
current := image.load("harbor.png")
batch := resource.preload(["harbor.png"])
for then
    status := resource.info(batch)
    ready := status.completed == 1
    free(status)
    if ready then break end
    await time.frame()
end
image.set_pixel(current, 0, 0, #ff9922)
next_level := resource.take_preloaded(batch, 0)
free(batch)
assert(image.get_pixel(next_level, 0, 0) == #336699)
free(current)
free(next_level)
```

A ready result can increase `resource.info(current).backing_references`
before you take it. The edit above can allocate a private copy at that
point. Each taken handle belongs to the game. Freeing a batch releases
the results still in it.

If you already freed the background, request it as usual. Blit can reuse
the original pixels after checking the file again, even during the short
idle period after the last handle was freed. Eviction or expiry means the
loader will decode the file again. Always wait for the result.

The same pattern works for a sound effect. Suppose a coin sound is still
playing as the next level requests `resource.preload(sounds = ["coin.wav"])`.
Even if you freed the first sound handle, the voice keeps the decoded
samples alive. When the file contents match, a ready result can share
those samples and temporarily raise the reference count. Take the new
handle at index 0 and play it to start a separate voice. The first voice
continues from its own position. Streamed sounds use separate decoders.

## Resource inspection / Asset watches

### Watch a sprite

This creates `tile.png` in a scratch directory. Edit that file while the window is open to see the sprite reload.

```blit
import image
import resource
import window
import draw

tile := image.create(64, 64, #ff6237)
image.save(tile, "tile.png")
resource.watch(tile, "tile.png")
window.create(320, 180, "Watch")

fn draw()
    draw.clear(#101113)
    draw.blit(tile, vec2(128, 58))
end

fn exit()
    resource.unwatch(tile)
    free(tile)
end
```

When changing levels, freeing a watched image or decoded sound makes its slot available immediately. You can keep up to 64 watches active. Use `resource.unwatch()` to stop updates while keeping an asset alive.

You can preload the next level while editing a watched file. The game batch takes priority. A watch may update later and skip intermediate edits.

## Paths

### Build an asset path

Join handles the separator. The result is `assets/sprites/hero.png`.

```blit
import path

folder := path.join("assets", "sprites")
print(path.join(folder, "hero.png"))
```

### Split a filename

The extension excludes the dot. Use it to choose an asset loader.

```blit
import path

file := "maps/arena.ldtk"
print(path.dirname(file))
print(path.basename(file))
print(path.extension(file))
```

### Resolve the project root

Compare a cleaned relative path with its absolute location. Neither call creates a file.

```blit
import path

name := "assets/../levels/start.json"
print(path.normalize(name))
print(path.resolve(name))
```

## Files and streams

### Write a log

Run the examples in a scratch folder. Writing replaces the file, then appending adds a second line.

```blit
import fs

fs.write_text("run.txt", "Start\n")
fs.append_text("run.txt", "Finish\n")
print(fs.read_text("run.txt"))
```

### Keep the last complete file

Use `fs.replace_text` for settings and `fs.replace_bytes` for raw data you want to keep if a write fails. Both can create a file in an existing directory. Direct writes with `fs.write_text` and `fs.write_bytes` truncate the old file first and can leave partial data.

```blit
import fs
import binary

try
    fs.replace_text("player.txt", "Ada")
    fs.replace_bytes("score.bin", binary.encode(120))
    print(fs.read_text("player.txt"), binary.decode(fs.read_bytes("score.bin")))
catch message
    print(message)
end
```

Each call replaces one file independently. Blit releases the temporary encoded bytes. Keep a named buffer and free it yourself if you need to retry. For a single game state, `binary.save` combines encoding and replacement.

Allow enough free space for the full new file beside the old one. Blit protects the temporary content and tries to remove it on failure. New files get normal creation permissions. For an existing file, Blit preserves access restrictions or reports an error. Windows locks can prevent replacement.

Choose a trusted directory and coordinate writers. Blit rejects a symbolic link or Windows reparse point at the destination. For hard links, only the requested name gets the new contents. Blit checks for changes before committing, but another writer could still change the name after that check. Replacement does not guarantee durability after a power loss.

### Read a byte range

Skip the first two bytes of a four-byte file. The returned bytes are the letters C and D in ASCII.

```blit
import fs

fs.write_text("letters.txt", "ABCD")
file := fs.open("letters.txt")
fs.seek(file, 2)
data := fs.read(file, 2)
print(data[0], data[1])
free(data)
free(file)
```

### List a directory

Create a folder and inspect its entries. The caller owns the list.

```blit
import fs

fs.mkdir("levels", parents = true)
fs.write_text("levels/start.txt", "Spawn")
names := fs.list("levels")
print(names)
free(names)
```

## Binary primitives

### Encode a level header

Use a fixed-size packed byte array for an external format. Here the level
number occupies the first two bytes and the score occupies the next four.
Use the same byte order when reading the file back. If the format requires
typed fields to be checked automatically, use a checked buffer instead.

```blit
import binary
import fs

header := binary.create(6)
binary.write_u16(header, 0, 3, endian = binary.endian.BIG)
binary.write_u32(header, 2, 1200, endian = binary.endian.BIG)
fs.write_bytes("header.bin", header)
free(header)
saved := fs.read_bytes("header.bin")
assert(binary.read_u16(saved, 0, binary.endian.BIG) == 3)
assert(binary.read_u32(saved, 2, binary.endian.BIG) == 1200)
free(saved)
```

## Binary primitives / Checked binary buffers

### Store two fields

Start the second 16-bit value two bytes after the first. Read it back using the same type and offset.

```blit
import binary

packet := binary.checked(4)
packet.write_u16(0, 7)
packet.write_u16(2, 9)
print(packet.read_u16(2))
free(packet)
```

## Binary primitives / Native saves

### Resume a run

Write a save in a scratch project, release the original state and read the score from the restored object.

```blit
import binary

run := {level := 3, score := 150}
binary.save("run.bls", run)
free(run)
saved := binary.load("run.bls")
print(saved.score)
free(saved)
```

### Upgrade a saved run

If a save fails to load, keep the original file and log the caught message.
In Blit 0.4 it includes the file path along with the byte offset and reason.
A call to `binary.decode` works on bytes in memory and has no filename.

Suppose a game update renames `points` to `score` and gives each player
three lives. Ordinary loads expect the original named dictionary definition.
Pass `plain_dicts = true` to read its saved fields even if that definition
has changed or disappeared.

Run this example in a scratch project. The last few lines create a sample
old save if needed. The upgrade keeps the original file and skips an
existing new slot. On the first run it prints `150 3`.

```blit
import binary
import fs

old_run := dict { version := 1, points := 0 }
run := dict { version := 2, score := 0, lives := 3 }

fn upgrade()
    if fs.exists("run-v2.bls") or not fs.exists("run-v1.bls") then return end
    try
        // A slot may contain a scalar or an owned collection.
        slot := [binary.load("run-v1.bls", plain_dicts = true)]
        defer free(slot)
        saved := slot[0]
        if type(saved) != "dict[string, any]" or get(saved, "version", 0) != 1 then
            print("Unrecognized save version")
            return
        end
        points := get(saved, "points", nil)
        if type(points) != "number" or points < 0 or points > 999999 then
            print("Invalid score")
            return
        end
        current := run(score = points)
        defer free(current)
        binary.save("run-v2.bls", current)
        print(current.score, current.lives)
    catch reason
        print(reason)
    end
end

// Create a sample save in a scratch project.
if not fs.exists("run-v1.bls") then
    first := old_run(points = 150)
    binary.save("run-v1.bls", first)
    free(first)
end
upgrade()
```

The game chooses its own version number independently of Blit's file
format. In the updated game you can remove the sample writer and the
`old_run` declaration. Load the new slot with `binary.load("run-v2.bls")`
to get a `run` again.

Use `binary.decode(bytes, plain_dicts = true)` for a save already in
memory. Both calls turn every named dictionary into a `dict[string, any]`
without running its initializers or lifecycle callbacks. An array of
players becomes an array of these dictionaries. Saved field types still
apply. Build a new value to change a field's type. Keep declarations for
any saved enums, including those in empty typed collections.

The one-element array owns any collection returned by the loader. Freeing
the array also works if the file contained a number or nil instead.

Plain dictionaries can use more memory than compact named dictionaries.
Use this option during migration and free the loaded root when finished.
Copy nested collections that must outlive it. If a file is damaged or from a newer game version, leave it
intact and offer the player another slot.

## JSON

### Parse an array

The first element has index zero. Reading index 1 prints 20.

```blit
import json

coins := json.parse("[10, 20, 30]")
print(coins[1])
free(coins)
```

### Encode a record

Pass a dictionary to the encoder so you do not have to build quoted keys by hand.

```blit
import json

player := { name := "Ada", level := 4 }
print(json.encode(player))
free(player)
```

### Save a setting

Use a scratch folder for `settings.json`. Load the written file and check that the boolean survived the round trip.

```blit
import fs
import json

options := { music := true }
fs.write_text("settings.json", json.encode(options))
free(options)
saved := json.parse(fs.read_text("settings.json"))
print(saved.music)
free(saved)
```

## Compression

### Compress repeated bytes

A new byte buffer contains zeros. Compare its size with the compressed result.

```blit
import binary
import compress

raw := binary.create(4096)
small := compress.encode(raw)
print(count(raw), count(small))
free(small)
free(raw)
```

### Decode gzip

Limit the decoded result to the known size. The first byte should still be 42.

```blit
import binary
import compress

raw := binary.create(128)
raw[0] = 42
data := compress.encode(raw, compress.format.GZIP)
copy_out := compress.decode(data, limit = 128)
print(copy_out[0])
free(copy_out)
free(data)
free(raw)
```

### Handle a size limit

The original data needs 128 bytes. Reject it when only 32 bytes are allowed.

```blit
import binary
import compress

raw := binary.create(128)
data := compress.encode(raw)
try
    result := compress.decode(data, limit = 32)
    free(result)
catch reason
    print(reason)
end
free(data)
free(raw)
```

## Asset archives

### Pack a level

Run in a scratch directory. Finish the archive before listing its entries. This writes `level.pack`.

```blit
import archive
import binary

pack := archive.create("level.pack")
data := binary.create(2)
data[0] = 7
archive.add(pack, "tiles.bin", data)
free(data)
archive.finish(pack)
names := archive.list(pack)
print(names)
free(names)
free(pack)
```

### Read an entry

This self-contained example builds a tiny archive, closes it and reopens it to read the first byte.

```blit
import archive
import binary

pack := archive.create("level.pack")
data := binary.create(2)
data[0] = 7
archive.add(pack, "tiles.bin", data)
free(data)
archive.finish(pack)
free(pack)
reader := archive.open("level.pack")
bytes := archive.read(reader, "tiles.bin")
print(bytes[0])
free(bytes)
free(reader)
```

## Asset archives / Virtual mounts

### Read through the file API

Mount a tiny archive under `level`. The mount keeps the data available after the original handle is released.

```blit
import archive
import binary
import fs

pack := archive.create("level.pack")
data := binary.create(2)
data[0] = 7
archive.add(pack, "tiles.bin", data)
free(data)
archive.finish(pack)
id := archive.mount(pack, "level")
free(pack)
print(fs.exists("level/tiles.bin"))
archive.unmount(id)
```

## Expansion packs

### Build a sample pack

Extract the [bonus level project](/source/expansion.zip). Run these commands from its root and copy the printed output file back to the project root as `bonus.xpack`.

```sh
cd bonus
blit build --xpack
```

### Inspect without mounting

Run this from the project root. Compare the game ID with the intended game before loading the pack.

```blit
import xpack

info := xpack.inspect("bonus.xpack")
print(info.id, info.game)
print(info.has_scripts)
free(info)
```

### List active packs

This standalone script prints zero when no expansions have been mounted. Inspection alone leaves the list unchanged.

```blit
import xpack

packs := xpack.mounted()
print(count(packs))
free(packs)
```
