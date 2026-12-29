#include "tile_import_internal.h"
#include "compression.h"
#include "game_value.h"
#include "paths.h"

#include <math.h>
#include <stdlib.h>
#include <zlib.h>

typedef struct {
    TileTilesetEntry *tiles;
    Vec2 image_size;
    uint32_t first_gid;
    uint32_t first_tile;
    size_t count;
} TiledSet;

typedef struct {
    TileImport *io;
    Tilemap *map;
    TiledSet *sets;
    size_t set_count;
    size_t cells;
} TiledMap;

typedef struct {
    int64_t x;
    int64_t y;
    int64_t width;
    int64_t height;
} TiledRegion;

static const char *tiled_image(TileImport *io, const char *path, Value source, Text filename, Image **result)
{
    Text transparent = tile_json_text(io, source, "transparentcolor");
    uint32_t key;
    if (transparent.length && !tile_import_color(transparent, &key)) {
        return "invalid Tiled image transparency key";
    }
    Image *image;
    const char *failure = tile_import_image(io, path, filename, &image);
    if (failure) {
        return failure;
    }
    if (transparent.length) {
        size_t count;
        failure = image_replace_color(image, key | 255u, 0, &count);
    }
    if (failure) {
        image_destroy(image);
    } else {
        *result = image;
    }
    return failure;
}

static int compare_tiles(const void *left, const void *right)
{
    const TileTilesetEntry *a = left, *b = right;
    return (a->local > b->local) - (a->local < b->local);
}

static int compare_sets(const void *left, const void *right)
{
    const TiledSet *a = left, *b = right;
    return (a->first_gid > b->first_gid) - (a->first_gid < b->first_gid);
}

static uint32_t lookup_tile(const TiledSet *set, uint32_t id)
{
    TileTilesetInfo info = {.first_gid = set->first_gid, .first_tile = set->first_tile,
                            .count = set->count, .entries = set->tiles};
    return tilemap_tile_for_gid(&info, set->first_gid + id);
}

static uint32_t lookup_gid(const TiledMap *importer, uint32_t gid)
{
    size_t first = 0, last = importer->set_count;
    while (first < last) {
        size_t middle = first + (last - first) / 2;
        if (importer->sets[middle].first_gid <= gid) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }
    return first ? lookup_tile(importer->sets + first - 1, gid - importer->sets[first - 1].first_gid) : 0;
}

static const char *tiled_shape(TileImport *io, Tilemap *map, int64_t tile, Value object, Vec2 tile_size)
{
    bool ellipse, point;
    double rotation;
    Vec2 origin, size;
    if (object.kind != VALUE_DICT || !tile_json_bool(io, object, "ellipse", false, &ellipse) ||
        !tile_json_bool(io, object, "point", false, &point) ||
        !tile_json_number(io, object, "rotation", 0, &rotation) ||
        !tile_json_number(io, object, "x", 0, &origin.x) || !tile_json_number(io, object, "y", 0, &origin.y) ||
        !tile_json_number(io, object, "width", 0, &size.x) || !tile_json_number(io, object, "height", 0, &size.y)) {
        return "invalid Tiled collision object";
    }
    if (point || tile_json_get(io, object, "polyline").kind != VALUE_NIL) {
        return NULL;
    }
    if (tile_json_get(io, object, "gid").kind != VALUE_NIL || tile_json_get(io, object, "text").kind != VALUE_NIL) {
        return "Tiled tile collision supports rectangles, ellipses and polygons";
    }
    Value polygon = tile_json_get(io, object, "polygon");
    Vec2 vertices[128];
    size_t count = 4;
    if (polygon.kind != VALUE_NIL) {
        if (!tile_json_count(io, polygon, sizeof vertices / sizeof *vertices, &count) || count < 3) {
            return "Tiled collision polygon needs 3..128 points";
        }
        for (size_t i = 0; i < count; ++i) {
            Value point_value = tile_json_at(io, polygon, i);
            if (!tile_json_number(io, point_value, "x", NAN, &vertices[i].x) ||
                !tile_json_number(io, point_value, "y", NAN, &vertices[i].y)) {
                return "invalid Tiled collision polygon point";
            }
        }
    } else if (!(size.x > 0 && size.y > 0)) {
        return "Tiled collision shape needs positive dimensions";
    } else if (ellipse) {
        count = 24;
        for (size_t i = 0; i < count; ++i) {
            double angle = 6.2831853071795864769 * (double)i / (double)count;
            vertices[i] = (Vec2){(1 + cos(angle)) * size.x * 0.5, (1 + sin(angle)) * size.y * 0.5};
        }
    } else {
        vertices[0] = (Vec2){0, 0};
        vertices[1] = (Vec2){size.x, 0};
        vertices[2] = size;
        vertices[3] = (Vec2){0, size.y};
    }
    const double tolerance = 1e-12;
    double angle = fmod(rotation, 360) * 0.01745329251994329577;
    double sine = sin(angle), cosine = cos(angle);
    for (size_t i = 0; i < count; ++i) {
        Vec2 vertex = vertices[i];
        Vec2 normalized = {(origin.x + cosine * vertex.x - sine * vertex.y) / tile_size.x,
                           (origin.y + sine * vertex.x + cosine * vertex.y) / tile_size.y};
        if (!(normalized.x >= -tolerance && normalized.x <= 1 + tolerance &&
              normalized.y >= -tolerance && normalized.y <= 1 + tolerance)) {
            return "Tiled collision shape extends outside its tile image";
        }
        vertices[i] = (Vec2){fmax(0, fmin(1, normalized.x)), fmax(0, fmin(1, normalized.y))};
    }
    return tilemap_add_collision_polygon(map, tile, vertices, count);
}

static const char *tiled_animation(TileImport *io, Tilemap *map, const TiledSet *set, int64_t tile, Value animation)
{
    if (animation.kind == VALUE_NIL) {
        return NULL;
    }
    size_t count;
    if (!tile_json_count(io, animation, 4096, &count) || !count) {
        return "invalid Tiled tile animation";
    }
    TileFrame *frames = malloc(count * sizeof *frames);
    if (!frames) {
        return "out of memory importing Tiled animation";
    }
    const char *failure = NULL;
    for (size_t i = 0; i < count; ++i) {
        Value frame = tile_json_at(io, animation, i);
        int64_t local, milliseconds;
        if (!tile_json_int(io, frame, "tileid", -1, 0, TILEMAP_CELL_ID, &local) ||
            !tile_json_int(io, frame, "duration", -1, 1, INT32_MAX, &milliseconds)) {
            failure = "Tiled tile frame needs a tile ID and positive millisecond duration";
            break;
        }
        frames[i] = (TileFrame){lookup_tile(set, (uint32_t)local), (uint64_t)milliseconds * UINT64_C(1000000)};
    }
    if (!failure) {
        failure = tilemap_animate(map, tile, frames, count);
    }
    free(frames);
    return failure;
}

static const char *tiled_tile_metadata(TiledMap *context, const TiledSet *set, Value tiles,
                                       size_t count, Vec2 default_size)
{
    TileImport *io = context->io;
    for (size_t i = 0; i < count; ++i) {
        Value definition = tile_json_at(io, tiles, i);
        int64_t local;
        if (!tile_json_int(io, definition, "id", -1, 0, TILEMAP_CELL_ID, &local)) {
            return "invalid Tiled tileset tile ID";
        }
        uint32_t tile = lookup_tile(set, (uint32_t)local);
        if (!tile) {
            return "Tiled tileset metadata refers to an unknown tile";
        }
        const char *failure = tile_import_properties(io, context->map, -1, tile,
            tile_json_get(io, definition, "properties"), "name", "value");
        if (!failure) {
            failure = tiled_animation(io, context->map, set, tile, tile_json_get(io, definition, "animation"));
        }
        if (failure) {
            return failure;
        }
        Value group = tile_json_get(io, definition, "objectgroup");
        if (group.kind != VALUE_NIL) {
            Vec2 size = default_size;
            Value objects = tile_json_get(io, group, "objects");
            size_t shape_count;
            if (!tile_json_count(io, objects, 64, &shape_count) ||
                !tile_json_number(io, definition, "imagewidth", size.x, &size.x) ||
                !tile_json_number(io, definition, "imageheight", size.y, &size.y) || !(size.x > 0 && size.y > 0)) {
                return "invalid Tiled tile collision group";
            }
            for (size_t j = 0; j < shape_count; ++j) {
                failure = tiled_shape(io, context->map, tile, tile_json_at(io, objects, j), size);
                if (failure) {
                    return failure;
                }
            }
        }
    }
    return NULL;
}

static const char *tiled_sheet(TiledMap *context, const char *path, TiledSet *set, Value source,
                                Text image_path, TilesetLayout layout)
{
    int64_t count, columns;
    TileImport *io = context->io;
    if (!tile_json_int(io, source, "tilecount", 0, 0, 65535, &count) ||
        !tile_json_int(io, source, "columns", 0, 0, 16384, &columns)) {
        return "invalid Tiled image sheet layout";
    }
    Image *image = NULL;
    const char *failure = tiled_image(io, path, source, image_path, &image);
    if (!failure) {
        ImageView size = image_view(image);
        set->image_size = (Vec2){size.width, size.height};
        int expected = (size.width - 2 * layout.margin + layout.spacing) / (layout.width + layout.spacing);
        if (columns && columns != expected) {
            failure = "Tiled tileset columns disagree with the image";
        }
    }
    if (!failure) {
        size_t before = tilemap_tile_count(context->map);
        int64_t first;
        failure = tilemap_add_tileset_count(context->map, image, layout, (size_t)count, &first);
        if (!failure) {
            set->first_tile = (uint32_t)first;
            set->count = tilemap_tile_count(context->map) - before;
        }
    }
    image_destroy(image);
    return failure;
}

static const char *tiled_collection(TiledMap *context, const char *path, TiledSet *set, Value tiles,
                                    size_t count, Vec2 offset)
{
    if (!count) {
        return "Tiled tileset needs a sheet image or an image collection";
    }
    set->tiles = malloc(count * sizeof *set->tiles);
    if (!set->tiles) {
        return "out of memory importing Tiled image collection";
    }
    set->count = count;
    TileImport *io = context->io;
    for (size_t i = 0; i < count; ++i) {
        Value definition = tile_json_at(io, tiles, i);
        int64_t local;
        if (!tile_json_int(io, definition, "id", -1, 0, TILEMAP_CELL_ID, &local)) {
            return "invalid Tiled image collection tile ID";
        }
        Image *image;
        const char *failure = tiled_image(io, path, definition, tile_json_text(io, definition, "image"), &image);
        if (failure) {
            return failure;
        }
        int64_t tile;
        failure = tilemap_add_tile(context->map, image, offset, false, &tile);
        image_destroy(image);
        if (failure) {
            return failure;
        }
        set->tiles[i] = (TileTilesetEntry){(uint32_t)local, (uint32_t)tile};
    }
    qsort(set->tiles, count, sizeof *set->tiles, compare_tiles);
    for (size_t i = 1; i < count; ++i) {
        if (set->tiles[i - 1].local == set->tiles[i].local) {
            return "duplicate Tiled image collection tile ID";
        }
    }
    return NULL;
}

static Vec2 tiled_object_pivot(const Tilemap *map, Text alignment)
{
    static const struct { const char *name; Vec2 pivot; } alignments[] = {
        {"topleft", {0, 0}}, {"top", {0.5, 0}}, {"topright", {1, 0}},
        {"left", {0, 0.5}}, {"center", {0.5, 0.5}}, {"right", {1, 0.5}},
        {"bottomleft", {0, 1}}, {"bottom", {0.5, 1}}, {"bottomright", {1, 1}},
    };
    for (size_t i = 0; i < sizeof alignments / sizeof *alignments; ++i) {
        if (tile_text_is(alignment, alignments[i].name)) {
            return alignments[i].pivot;
        }
    }
    return (Vec2){tilemap_projection(map) == TILEMAP_ISOMETRIC ? 0.5 : 0, 1};
}

static const char *tiled_tileset(TiledMap *context, const char *path, Text source_path, TiledSet *set, Value source)
{
    TileImport *io = context->io;
    int64_t width, height, margin, spacing;
    Vec2 offset;
    Value shift = tile_json_get(io, source, "tileoffset");
    if (!tile_json_int(io, source, "tilewidth", -1, 1, 16384, &width) ||
        !tile_json_int(io, source, "tileheight", -1, 1, 16384, &height) ||
        !tile_json_int(io, source, "margin", 0, 0, 16384, &margin) ||
        !tile_json_int(io, source, "spacing", 0, 0, 16384, &spacing) ||
        !tile_json_number(io, shift, "x", 0, &offset.x) || !tile_json_number(io, shift, "y", 0, &offset.y)) {
        return "invalid Tiled tileset dimensions or offset";
    }
    Value tiles = tile_json_get(io, source, "tiles");
    size_t count = 0;
    if (tiles.kind != VALUE_NIL && !tile_json_count(io, tiles, 65535, &count)) {
        return "invalid Tiled tileset definitions";
    }
    Text image = tile_json_text(io, source, "image");
    TilesetLayout layout = {(int)width, (int)height, (int)margin, (int)spacing, offset};
    const char *failure = image.length ? tiled_sheet(context, path, set, source, image, layout) :
        tiled_collection(context, path, set, tiles, count, offset);
    if (!failure) {
        TileTilesetInfo info = {.name = tile_json_text(io, source, "name"), .source_path = source_path,
            .image_path = image, .image_size = set->image_size, .layout = layout, .uid = -1,
            .object_pivot = tiled_object_pivot(context->map, tile_json_text(io, source, "objectalignment")),
            .first_gid = set->first_gid, .first_tile = set->first_tile, .count = set->count, .entries = set->tiles};
        failure = tilemap_record_tileset(context->map, info);
    }
    return failure ? failure : tiled_tile_metadata(context, set, tiles, count, (Vec2){(double)width, (double)height});
}

static const char *tiled_sets(TiledMap *context, const char *path, Value list)
{
    TileImport *io = context->io;
    if (list.kind == VALUE_NIL) {
        return NULL;
    }
    if (!tile_json_count(io, list, 65535, &context->set_count)) {
        return "invalid Tiled tilesets array";
    }
    if (!context->set_count) {
        return NULL;
    }
    context->sets = calloc(context->set_count, sizeof *context->sets);
    if (!context->sets) {
        return "out of memory importing Tiled tilesets";
    }
    for (size_t i = 0; i < context->set_count; ++i) {
        Value entry = tile_json_at(io, list, i);
        int64_t gid;
        if (!tile_json_int(io, entry, "firstgid", -1, 1, TILEMAP_CELL_ID, &gid)) {
            return "Tiled tileset needs a positive firstgid";
        }
        TiledSet *set = context->sets + i;
        set->first_gid = (uint32_t)gid;
        Text source = tile_json_text(io, entry, "source");
        const char *failure;
        if (!source.length) {
            failure = tiled_tileset(context, path, source, set, entry);
        } else {
            char *external;
            failure = tile_import_path(path, source, &external);
            if (!failure) {
                Value root;
                failure = tile_import_json(io, external, &root);
                if (!failure) {
                    failure = tiled_tileset(context, external, source, set, root);
                    failure = tile_import_error(io, external, failure);
                    heap_free(io->heap, root);
                }
                free(external);
            }
        }
        if (failure) {
            return failure;
        }
    }
    qsort(context->sets, context->set_count, sizeof *context->sets, compare_sets);
    for (size_t i = 0; i < context->set_count; ++i) {
        const TiledSet *set = context->sets + i;
        uint32_t maximum = set->tiles ? set->tiles[set->count - 1].local : (uint32_t)set->count - 1;
        if (maximum > TILEMAP_CELL_ID - set->first_gid ||
            (i + 1 < context->set_count && set->first_gid + maximum >= context->sets[i + 1].first_gid)) {
            return "overlapping or out-of-range Tiled tileset IDs";
        }
    }
    return NULL;
}

static int base64_digit(unsigned char ch)
{
    if (ch >= 'A' && ch <= 'Z') {
        return ch - 'A';
    }
    if (ch >= 'a' && ch <= 'z') {
        return ch - 'a' + 26;
    }
    if (ch >= '0' && ch <= '9') {
        return ch - '0' + 52;
    }
    if (ch == '+' || ch == '/') {
        return ch == '+' ? 62 : 63;
    }
    return ch == '=' ? 64 : -1;
}

static const char *tiled_base64(Text source, FileBytes *result)
{
    FileBytes data = {0};
    data.capacity = source.length / 4 * 3;
    if (!data.capacity) {
        return "missing Tiled base64 cell data";
    }
    data.data = malloc(data.capacity);
    if (!data.data) {
        return "out of memory decoding Tiled base64";
    }
    unsigned group[4], used = 0;
    bool padded = false;
    for (size_t i = 0; i < source.length; ++i) {
        unsigned char ch = (unsigned char)source.data[i];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            continue;
        }
        int digit = base64_digit(ch);
        if (digit < 0 || padded) {
            free(data.data);
            return "invalid Tiled base64 character or padding";
        }
        group[used++] = (unsigned)digit;
        if (used == 4) {
            bool short_group = group[2] == 64, short_end = group[3] == 64;
            if (group[0] == 64 || group[1] == 64 ||
                (short_group && (!short_end || (group[1] & 15))) ||
                (!short_group && short_end && (group[2] & 3))) {
                free(data.data);
                return "invalid Tiled base64 padding";
            }
            data.data[data.count++] = (uint8_t)((group[0] << 2) | (group[1] >> 4));
            if (!short_group) {
                data.data[data.count++] = (uint8_t)((group[1] << 4) | (group[2] >> 2));
            }
            if (!short_end) {
                data.data[data.count++] = (uint8_t)((group[2] << 6) | group[3]);
            }
            used = 0;
            padded = short_end;
        }
    }
    if (used || !data.count) {
        free(data.data);
        return "incomplete Tiled base64 cell data";
    }
    *result = data;
    return NULL;
}

static const char *tiled_cell_bytes(Text data, Text compression, size_t expected, FileBytes *decoded)
{
    FileBytes encoded = {0};
    const char *failure = tiled_base64(data, &encoded);
    if (failure) {
        return failure;
    }
    if (!compression.length) {
        *decoded = encoded;
    } else {
        if (tile_text_is(compression, "zlib")) {
            decoded->data = malloc(expected);
            if (!decoded->data) {
                failure = "out of memory decoding Tiled cell data";
            } else {
                uLong source_size = (uLong)encoded.count;
                uLongf decoded_size = (uLongf)expected;
                int status = uncompress2(decoded->data, &decoded_size, encoded.data, &source_size);
                if (status != Z_OK || source_size != (uLong)encoded.count) {
                    failure = "invalid or oversized Tiled zlib cell data";
                }
                decoded->count = (size_t)decoded_size;
            }
        } else if (tile_text_is(compression, "gzip") || tile_text_is(compression, "zstd")) {
            failure = compression_decode(compression_format(compression), encoded.data, encoded.count, expected, decoded);
        } else {
            failure = "unknown Tiled tile-layer compression";
        }
        free(encoded.data);
    }
    if (!failure && decoded->count != expected) {
        failure = "Tiled cell byte count disagrees with layer dimensions";
    }
    return failure;
}

static const char *tiled_region(TiledMap *context, int64_t layer, TiledRegion region, Value data,
                                 Text encoding, Text compression)
{
    if ((!region.width != !region.height) || region.width > TILE_IMPORT_CELL_LIMIT ||
        (region.width && region.height > TILE_IMPORT_CELL_LIMIT / region.width)) {
        return "invalid or oversized Tiled tile-layer region";
    }
    size_t count = (size_t)(region.width * region.height);
    if (count > TILE_IMPORT_CELL_LIMIT - context->cells) {
        return "Tiled cell import limit exceeded";
    }
    if (count && (!tilemap_in_bounds(context->map, region.x, region.y) ||
        !tilemap_in_bounds(context->map, region.x + region.width - 1, region.y + region.height - 1))) {
        return "Tiled layer region falls outside the tilemap";
    }
    context->cells += count;
    TileImport *io = context->io;
    FileBytes decoded = {0};
    const char *failure = NULL;
    if (value_type(data) == TYPE_STRING && tile_text_is(encoding, "base64") && count) {
        failure = tiled_cell_bytes(value_string_text(data), compression, count * 4, &decoded);
    } else {
        size_t items;
        if (compression.length || (encoding.length && !tile_text_is(encoding, "csv")) ||
            !tile_json_count(io, data, TILE_IMPORT_CELL_LIMIT, &items) || items != count) {
            failure = "Tiled tile data must match its dimensions and encoding";
        }
    }
    for (size_t i = 0; i < count && !failure; ++i) {
        uint32_t packed;
        if (decoded.data) {
            const uint8_t *bytes = decoded.data + i * 4;
            packed = (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
        } else {
            int64_t value;
            if (!value_as_integer(tile_json_at(io, data, i), &value) || value < 0 || value > UINT32_MAX) {
                failure = "Tiled global tile ID needs an unsigned 32-bit integer";
                break;
            }
            packed = (uint32_t)value;
        }
        uint32_t gid = packed & TILEMAP_CELL_ID;
        if (gid) {
            uint32_t tile = lookup_gid(context, gid);
            if (!tile) {
                failure = "Tiled layer refers to an unknown global tile ID";
                break;
            }
            packed = tile | (packed & (TILEMAP_CELL_FLIP_X | TILEMAP_CELL_FLIP_Y | TILEMAP_CELL_DIAGONAL));
        } else {
            packed = 0;
        }
        int64_t x = region.x + (int64_t)i % region.width;
        int64_t y = region.y + (int64_t)i / region.width;
        failure = tilemap_set_cell(context->map, layer, x, y, packed);
    }
    free(decoded.data);
    return failure;
}

static bool tiled_dimensions(TileImport *io, Value source, Vec2 fallback, TiledRegion *region)
{
    return tile_json_int(io, source, "x", 0, -1048576, 1048576, &region->x) &&
           tile_json_int(io, source, "y", 0, -1048576, 1048576, &region->y) &&
           tile_json_int(io, source, "width", (int64_t)fallback.x, 0, 1048576, &region->width) &&
           tile_json_int(io, source, "height", (int64_t)fallback.y, 0, 1048576, &region->height);
}

static const char *tiled_cells(TiledMap *context, int64_t layer, Value source)
{
    TileImport *io = context->io;
    TiledRegion region;
    if (!tiled_dimensions(io, source, tilemap_size(context->map), &region)) {
        return "invalid Tiled layer dimensions";
    }
    Text encoding = tile_json_text(io, source, "encoding"), compression = tile_json_text(io, source, "compression");
    Value chunks = tile_json_get(io, source, "chunks");
    if (chunks.kind == VALUE_NIL) {
        return tiled_region(context, layer, region, tile_json_get(io, source, "data"), encoding, compression);
    }
    size_t count;
    if (!tile_json_count(io, chunks, 65535, &count)) {
        return "invalid Tiled layer chunks array";
    }
    for (size_t i = 0; i < count; ++i) {
        Value chunk = tile_json_at(io, chunks, i);
        TiledRegion part;
        if (!tiled_dimensions(io, chunk, (Vec2){-1, -1}, &part) || !part.width || !part.height) {
            return "invalid Tiled chunk dimensions";
        }
        part.x += region.x;
        part.y += region.y;
        const char *failure = tiled_region(context, layer, part, tile_json_get(io, chunk, "data"), encoding, compression);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *tiled_image_layer(TiledMap *context, const char *path, int64_t layer, Value source)
{
    TileImport *io = context->io;
    bool repeat_x, repeat_y;
    if (!tile_json_bool(io, source, "repeatx", false, &repeat_x) ||
        !tile_json_bool(io, source, "repeaty", false, &repeat_y)) {
        return "invalid Tiled image layer repeat options";
    }
    Text filename = tile_json_text(io, source, "image");
    if (!filename.length) {
        return NULL;
    }
    Image *image;
    const char *failure = tiled_image(io, path, source, filename, &image);
    if (!failure) {
        failure = tilemap_set_layer_image(context->map, layer, image, repeat_x, repeat_y);
        image_destroy(image);
    }
    return failure;
}

static const char *tiled_layers(TiledMap *context, const char *path, Value list, TileLayerInfo parent,
                                uint32_t parent_tint, Vec2 parent_parallax, unsigned depth)
{
    TileImport *io = context->io;
    size_t count;
    if (depth == 32 || !tile_json_count(io, list, 256, &count)) {
        return "invalid Tiled layers array or group nesting exceeds 31";
    }
    for (size_t i = 0; i < count; ++i) {
        Value source = tile_json_at(io, list, i);
        Text type = tile_json_text(io, source, "type");
        TileLayerInfo info = {.name = tile_json_text(io, source, "name")};
        if (!tile_json_number(io, source, "offsetx", 0, &info.offset.x) ||
            !tile_json_number(io, source, "offsety", 0, &info.offset.y) ||
            !tile_json_number(io, source, "opacity", 1, &info.opacity) ||
            !tile_json_bool(io, source, "visible", true, &info.visible) || info.opacity < 0 || info.opacity > 1) {
            return "invalid Tiled layer opacity, offset or visibility";
        }
        info.offset.x += parent.offset.x;
        info.offset.y += parent.offset.y;
        info.opacity *= parent.opacity;
        info.visible &= parent.visible;
        Vec2 parallax;
        if (!tile_json_number(io, source, "parallaxx", 1, &parallax.x) ||
            !tile_json_number(io, source, "parallaxy", 1, &parallax.y)) {
            return "invalid Tiled layer parallax";
        }
        parallax.x *= parent_parallax.x;
        parallax.y *= parent_parallax.y;
        if (!isfinite(parallax.x) || !isfinite(parallax.y)) {
            return "inherited Tiled parallax exceeds the supported range";
        }
        if (!info.name.length) {
            info.name = text_from_cstr("Layer");
        }
        bool group = tile_text_is(type, "group"), tiles = tile_text_is(type, "tilelayer");
        bool objects = tile_text_is(type, "objectgroup"), image = tile_text_is(type, "imagelayer");
        if (!group && !tiles && !objects && !image) {
            return "unknown Tiled layer type";
        }
        if (image) {
            Vec2 shift;
            if (!tile_json_number(io, source, "x", 0, &shift.x) || !tile_json_number(io, source, "y", 0, &shift.y)) {
                return "invalid Tiled image layer position";
            }
            info.offset.x += shift.x;
            info.offset.y += shift.y;
        }
        uint32_t tint = UINT32_MAX;
        Text color = tile_json_text(io, source, "tintcolor");
        if (color.length && !tile_import_color(color, &tint)) {
            return "invalid Tiled layer tint color";
        }
        tint = color_multiply(parent_tint, tint);
        int64_t layer;
        const char *failure = tilemap_add_layer(context->map, info, &layer);
        if (!failure) {
            Vec2 size = tilemap_size(context->map);
            int64_t id, width, height;
            if (!tile_json_int(io, source, "id", 0, 0, INT32_MAX, &id) ||
                !tile_json_int(io, source, "width", (int64_t)size.x, 0, INT32_MAX, &width) ||
                !tile_json_int(io, source, "height", (int64_t)size.y, 0, INT32_MAX, &height)) {
                return "invalid Tiled layer ID or dimensions";
            }
            TileLayerKind kind = group ? TILE_LAYER_GROUP : objects ? TILE_LAYER_ENTITIES : image ? TILE_LAYER_IMAGE : TILE_LAYER_TILES;
            TileLayerSource metadata = {.image_path = image ? tile_json_text(io, source, "image") : (Text){0},
                .id = id, .definition_uid = -1, .size = {(double)width, (double)height},
                .cell_size = tilemap_tile_size(context->map), .parallax = parallax, .kind = kind};
            failure = tilemap_set_layer_source(context->map, layer, metadata);
        }
        if (!failure) {
            tilemap_set_layer_tint(context->map, layer, tint);
            failure = tile_import_properties(io, context->map, layer, 0, tile_json_get(io, source, "properties"), "name", "value");
        }
        if (!failure && group) {
            failure = tiled_layers(context, path, tile_json_get(io, source, "layers"), info, tint, parallax, depth + 1);
        } else if (!failure && tiles) {
            failure = tiled_cells(context, layer, source);
        } else if (!failure && objects) {
            failure = tile_import_layer_data(io, context->map, layer, tile_json_get(io, source, "objects"));
        } else if (!failure && image) {
            failure = tiled_image_layer(context, path, layer, source);
        }
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *import_tiled(TileImport *io, const char *path, Value root,
                              bool automatic, bool unscaled, Tilemap **result)
{
    int64_t width, height, tile_width, tile_height;
    bool infinite;
    TilemapProjection projection;
    Text orientation = tile_json_text(io, root, "orientation");
    if (tile_text_is(orientation, "orthogonal")) {
        projection = TILEMAP_ORTHOGONAL;
    } else if (tile_text_is(orientation, "isometric")) {
        projection = TILEMAP_ISOMETRIC;
    } else {
        return "Tiled map orientation must be orthogonal or isometric";
    }
    if (!tile_json_int(io, root, "width", -1, 0, 1048576, &width) ||
        !tile_json_int(io, root, "height", -1, 0, 1048576, &height) ||
        !tile_json_int(io, root, "tilewidth", -1, 1, 16384, &tile_width) ||
        !tile_json_int(io, root, "tileheight", -1, 1, 16384, &tile_height) ||
        !tile_json_bool(io, root, "infinite", false, &infinite) || (!infinite && (!width || !height))) {
        return "invalid Tiled map dimensions or infinite flag";
    }
    TiledMap context = {.io = io};
    const char *failure = tilemap_create(infinite ? 0 : width, infinite ? 0 : height,
        tile_width, tile_height, projection, automatic, unscaled, &context.map);
    if (failure) {
        return failure;
    }
    if (projection == TILEMAP_ISOMETRIC && !infinite) {
        tilemap_set_origin(context.map, (Vec2){(double)height * (double)tile_width * 0.5, 0});
    } else if (projection == TILEMAP_ORTHOGONAL) {
        Text order = tile_json_text(io, root, "renderorder");
        bool left = tile_text_is(order, "left-down") || tile_text_is(order, "left-up");
        bool up = tile_text_is(order, "right-up") || tile_text_is(order, "left-up");
        if (order.length && !left && !up && !tile_text_is(order, "right-down")) {
            failure = "invalid Tiled orthogonal render order";
        }
        tilemap_set_orthogonal_order(context.map, left, up);
    }
    if (!failure) {
        Text identifier = path_basename(path);
        Text extension = path_extension(path);
        if (extension.length && extension.length < identifier.length) {
            identifier.length -= extension.length + 1;
        }
        TileLevelInfo info = {.identifier = identifier, .name = identifier, .uid = -1, .format = TILE_IMPORT_TILED,
                              .source_path = text_from_cstr(path)};
        Text background = tile_json_text(io, root, "backgroundcolor");
        info.has_background_color = background.length != 0;
        if (info.has_background_color && !tile_import_color(background, &info.background_color)) {
            failure = "invalid Tiled map background color";
        } else if (!tile_json_number(io, root, "parallaxoriginx", 0, &info.parallax_origin.x) ||
                   !tile_json_number(io, root, "parallaxoriginy", 0, &info.parallax_origin.y)) {
            failure = "invalid Tiled map parallax origin";
        } else {
            failure = tilemap_set_level_info(context.map, info);
        }
    }
    if (!failure) {
        failure = tiled_sets(&context, path, tile_json_get(io, root, "tilesets"));
    }
    if (!failure) {
        failure = tile_import_properties(io, context.map, -1, 0, tile_json_get(io, root, "properties"), "name", "value");
    }
    if (!failure) {
        failure = tiled_layers(&context, path, tile_json_get(io, root, "layers"),
                               (TileLayerInfo){.opacity = 1, .visible = true}, UINT32_MAX, (Vec2){1, 1}, 0);
    }
    if (context.sets) {
        for (size_t i = 0; i < context.set_count; ++i) {
            free(context.sets[i].tiles);
        }
    }
    free(context.sets);
    if (failure) {
        tilemap_destroy(context.map);
    } else {
        tilemap_reset_dirty(context.map);
        *result = context.map;
    }
    return failure;
}

const char *tile_import_tiled(TileImport *io, const char *path, Value root,
                              bool automatic, bool unscaled, Tilemap **result)
{
    const char *failure = import_tiled(io, path, root, automatic, unscaled, result);
    return tile_import_error(io, path, failure);
}
