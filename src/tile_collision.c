#include "tile_collision.h"
#include "tile_import_internal.h"
#include "game_value.h"
#include "json.h"
#include "physics.h"
#include "polygon.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { CHUNK_AREA = TILEMAP_CHUNK_SIDE * TILEMAP_CHUNK_SIDE, MATERIAL_CACHE_SIZE = 128 };

typedef struct {
    double friction, bounce;
    int64_t layer, mask;
    bool sensor, enabled;
} Surface;

typedef struct {
    int x, y;
} ChunkOrigin;

typedef struct {
    ChunkOrigin *origins;
    size_t count, capacity;
    Vec2 layer_offset;
} CollisionLayout;

struct TileCollision {
    Value map, world;
    uint64_t layer_id;
    Vec2 position;
    Surface defaults;
    bool values[256];
    CollisionLayout layout;
};

typedef struct {
    uint32_t tile;
    Surface surface;
    bool full;
} TileMaterial;

typedef struct {
    TileImport *io;
    const TileCollision *collision;
    Tilemap *map;
    PhysicsWorld *world;
    int64_t layer_index;
    Surface layer;
    Vec2 offset;
    Vec2 tile_size;
    TileMaterial cache[MATERIAL_CACHE_SIZE];
} CollisionBuild;

typedef struct {
    PhysicsWorld *world;
    PhysicsBody *body;
    Vec2 position;
} StaticBody;

static const Value nil = {.kind = VALUE_NIL};

static const char *heap_error(HeapStatus status)
{
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

typedef struct {
    TileImport *io;
    Value shapes;
} ShapeSnapshot;

static const char *append_shape(void *context, const Vec2 *points, size_t count)
{
    ShapeSnapshot *snapshot = context;
    TileImport *io = snapshot->io;
    PolygonContour contour;
    if (polygon_contour(points, count, DBL_MAX, &contour) != POLYGON_OK) {
        return "tile collision must form a simple polygon with nonzero area in world coordinates";
    }
    Value polygon;
    HeapStatus status = heap_make_array(io->heap, TYPE_VEC2, 0, io->frame, io->site, &polygon);
    if (status != HEAP_OK) {
        return heap_error(status);
    }
    status = heap_array_reserve(io->heap, polygon, count);
    for (size_t i = 0; i < count && status == HEAP_OK; ++i) {
        status = heap_array_add(io->heap, polygon, value_vec2(points[i].x, points[i].y), false);
    }
    if (status == HEAP_OK) {
        status = heap_array_add(io->heap, snapshot->shapes, polygon, true);
    }
    if (status != HEAP_OK) {
        heap_free(io->heap, polygon);
    }
    return heap_error(status);
}

const char *tile_collision_shapes(TileImport *io, Tilemap *map, int64_t layer, Rect cells, Vec2 position, Value *result)
{
    ShapeSnapshot snapshot = {.io = io};
    HeapStatus status = heap_make_array(io->heap, TYPE_ARRAY, 0, io->frame, io->site, &snapshot.shapes);
    if (status != HEAP_OK) {
        return heap_error(status);
    }
    const char *failure = tilemap_visit_collision(map, layer, cells, position, append_shape, &snapshot);
    if (failure) {
        heap_free(io->heap, snapshot.shapes);
    } else {
        *result = snapshot.shapes;
    }
    return failure;
}

static Vec2 plus(Vec2 a, Vec2 b)
{
    return (Vec2){a.x + b.x, a.y + b.y};
}

static bool vector_equal(Vec2 a, Vec2 b)
{
    return a.x == b.x && a.y == b.y;
}

void tile_collision_destroy(TileCollision *collision)
{
    free(collision->layout.origins);
    free(collision);
}

static bool read_surface(TileImport *io, Value properties, Surface *surface)
{
    return tile_json_number(io, properties, "friction", surface->friction, &surface->friction) &&
        tile_json_number(io, properties, "bounce", surface->bounce, &surface->bounce) &&
        tile_json_int(io, properties, "collision_layer", surface->layer, INT64_MIN, INT64_MAX, &surface->layer) &&
        tile_json_int(io, properties, "collision_mask", surface->mask, INT64_MIN, INT64_MAX, &surface->mask) &&
        tile_json_bool(io, properties, "sensor", surface->sensor, &surface->sensor) &&
        tile_json_bool(io, properties, "collision", surface->enabled, &surface->enabled) &&
        surface->friction >= 0 && surface->friction <= 10 &&
        surface->bounce >= 0 && surface->bounce <= 1 && surface->layer != 0;
}

static const char *build_context(TileImport *io, const TileCollision *collision, CollisionBuild *build)
{
    build->io = io;
    build->collision = collision;
    build->layer = collision->defaults;
    HeapStatus status = heap_get_tilemap(io->heap, collision->map, &build->map);
    if (status == HEAP_OK) {
        status = heap_get_physics_world(io->heap, collision->world, &build->world);
    }
    if (status != HEAP_OK) {
        return heap_error(status);
    }
    build->layer_index = tilemap_layer_from_id(build->map, collision->layer_id);
    if (build->layer_index < 0) {
        return NULL;
    }
    TileLayerInfo info;
    const char *failure = tilemap_get_layer(build->map, build->layer_index, &info);
    if (failure) {
        return failure;
    }
    build->offset = plus(info.offset, collision->position);
    build->tile_size = tilemap_tile_size(build->map);
    Text source;
    failure = tilemap_properties(build->map, build->layer_index, 0, &source);
    if (failure) {
        return failure;
    }
    Value properties;
    size_t offset;
    failure = json_parse(io->heap, source, io->frame, io->site, &properties, &offset);
    if (failure) {
        return failure;
    }
    bool valid = read_surface(io, properties, &build->layer);
    heap_free(io->heap, properties);
    return valid ? NULL : "invalid collision material on layer";
}

static bool is_full_tile(const Tilemap *map, uint32_t cell)
{
    const Vec2 *points;
    if (tilemap_collision_polygon(map, cell, 0, &points) != 4) {
        return false;
    }
    unsigned corners = 0;
    for (size_t i = 0; i < 4; ++i) {
        Vec2 p = points[i];
        if ((p.x != 0 && p.x != 1) || (p.y != 0 && p.y != 1)) {
            return false;
        }
        corners |= 1u << ((unsigned)p.x + 2u * (unsigned)p.y);
    }
    return corners == 15 && !tilemap_collision_polygon(map, cell, 1, &points);
}

static const char *tile_material(CollisionBuild *build, uint32_t cell, const TileMaterial **out)
{
    uint32_t tile = cell & TILEMAP_CELL_ID;
    TileMaterial *entry = &build->cache[tile % MATERIAL_CACHE_SIZE];
    if (entry->tile == tile) {
        *out = entry;
        return NULL;
    }
    Text source;
    const char *failure = tilemap_properties(build->map, -1, tile, &source);
    if (failure) {
        return failure;
    }
    Surface surface = build->layer;
    TileImport *io = build->io;
    Value properties;
    size_t offset;
    failure = json_parse(io->heap, source, io->frame, io->site, &properties, &offset);
    if (failure) {
        return failure;
    }
    int64_t grid_value = 0;
    const TileLayerSource *layer = tilemap_layer_source(build->map, build->layer_index);
    bool int_grid = layer->kind == TILE_LAYER_INT_GRID;
    bool valid = read_surface(io, properties, &surface) &&
        (!int_grid || tile_json_int(io, properties, "value", 0, 0, 255, &grid_value));
    heap_free(io->heap, properties);
    if (!valid) {
        return "invalid collision material or IntGrid value on tile";
    }
    surface.enabled = surface.enabled && (!int_grid || build->collision->values[grid_value]);
    *entry = (TileMaterial){tile, surface, is_full_tile(build->map, cell)};
    *out = entry;
    return NULL;
}

static const char *static_shape(StaticBody *body, Surface surface, PhysicsShapeOptions options)
{
    if (!body->body) {
        PhysicsBodyOptions transform = {.position = body->position};
        const char *failure = physics_body_create(body->world, PHYSICS_STATIC, &transform, &body->body);
        if (failure) {
            return failure;
        }
    }
    options.layer = (uint64_t)surface.layer;
    options.mask = (uint64_t)surface.mask;
    options.friction = surface.friction;
    options.bounce = surface.bounce;
    options.sensor = surface.sensor;
    return physics_body_add_shape(body->body, &options);
}

static const char *static_polygon(StaticBody *body, Surface surface, Vec2 *points, size_t count)
{
    if (count > 3 && vector_equal(points[0], points[count - 1])) {
        --count;
    }
    PolygonPart parts[POLYGON_PART_LIMIT];
    size_t part_count;
    if (polygon_partition(points, count, 1e9, POLYGON_PART_VERTICES, parts, &part_count) != POLYGON_OK) {
        return "collision polygon must be simple, finite and have a nonzero area";
    }
    for (size_t i = 0; i < part_count; ++i) {
        Vec2 vertices[POLYGON_PART_VERTICES];
        for (size_t j = 0; j < parts[i].count; ++j) {
            vertices[j] = points[parts[i].indices[j]];
        }
        const char *failure = static_shape(body, surface, (PhysicsShapeOptions){
            .kind = PHYSICS_POLYGON, .points = vertices, .count = parts[i].count, .simplify_hull = true,
        });
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *finish_body(TileImport *io, StaticBody *body, const char *failure, Value *result)
{
    *result = nil;
    if (body->body && !failure) {
        failure = heap_error(heap_make_physics_body(io->heap, body->body, io->frame, io->site, result));
        if (!failure) {
            physics_body_bind(body->body, result->as.object.handle);
            return NULL;
        }
    }
    physics_body_destroy(body->body);
    return failure;
}

static Vec2 cell_delta(const CollisionBuild *build, Vec2 local)
{
    Vec2 size = build->tile_size;
    if (tilemap_projection(build->map) == TILEMAP_ISOMETRIC) {
        return (Vec2){(local.x - local.y) * size.x * 0.5, (local.x + local.y) * size.y * 0.5};
    }
    return (Vec2){local.x * size.x, local.y * size.y};
}

static const char *tile_polygons(CollisionBuild *build, StaticBody *body, Surface surface, uint32_t cell, Vec2 local)
{
    const Vec2 *vertices;
    size_t count;
    for (size_t i = 0; (count = tilemap_collision_polygon(build->map, cell, i, &vertices)) != 0; ++i) {
        Vec2 points[TILEMAP_COLLISION_POINTS];
        for (size_t j = 0; j < count; ++j) {
            points[j] = cell_delta(build, plus(local, tilemap_transform_cell_point(cell, vertices[j])));
        }
        const char *failure = static_polygon(body, surface, points, count);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static bool mergeable(Surface a, Surface b)
{
    return b.enabled && a.layer == b.layer && a.mask == b.mask &&
        a.friction == b.friction && a.bounce == b.bounce && a.sensor == b.sensor;
}

static const char *solid_rectangle(CollisionBuild *build, StaticBody *body, Surface surface,
                                   size_t x, size_t y, size_t width, size_t height)
{
    Vec2 origin = {(double)x, (double)y}, size = {(double)width, (double)height};
    if (tilemap_projection(build->map) == TILEMAP_ORTHOGONAL) {
        return static_shape(body, surface, (PhysicsShapeOptions){.kind = PHYSICS_RECT, .size = cell_delta(build, size),
            .center = cell_delta(build, (Vec2){origin.x + size.x * 0.5, origin.y + size.y * 0.5})});
    }
    Vec2 points[] = {
        cell_delta(build, origin), cell_delta(build, (Vec2){origin.x + size.x, origin.y}),
        cell_delta(build, plus(origin, size)), cell_delta(build, (Vec2){origin.x, origin.y + size.y}),
    };
    return static_polygon(body, surface, points, sizeof points / sizeof *points);
}

static const char *merge_chunk(CollisionBuild *build, StaticBody *body, Surface cells[CHUNK_AREA])
{
    const size_t side = TILEMAP_CHUNK_SIDE;
    for (size_t y = 0; y < side; ++y) {
        for (size_t x = 0; x < side; ++x) {
            Surface surface = cells[y * side + x];
            if (!surface.enabled) {
                continue;
            }
            size_t right = x + 1, bottom = y + 1;
            while (right < side && mergeable(surface, cells[y * side + right])) {
                ++right;
            }
            while (bottom < side) {
                size_t column = x;
                while (column < right && mergeable(surface, cells[bottom * side + column])) {
                    ++column;
                }
                if (column != right) {
                    break;
                }
                ++bottom;
            }
            const char *failure = solid_rectangle(build, body, surface, x, y, right - x, bottom - y);
            if (failure) {
                return failure;
            }
            for (size_t row = y; row < bottom; ++row) {
                for (size_t column = x; column < right; ++column) {
                    cells[row * side + column].enabled = false;
                }
            }
        }
    }
    return NULL;
}

static const char *build_chunk(CollisionBuild *build, TileChunkView chunk, Value *result)
{
    *result = nil;
    if (!chunk.cells || !build->layer.enabled) {
        return NULL;
    }
    const size_t side = TILEMAP_CHUNK_SIDE;
    Vec2 position = tilemap_to_world(build->map, (Vec2){chunk.x, chunk.y}, false);
    StaticBody body = {.world = build->world, .position = plus(position, build->offset)};
    Surface full[CHUNK_AREA] = {0};
    const char *failure = NULL;
    for (size_t i = 0; i < CHUNK_AREA && !failure; ++i) {
        uint32_t cell = chunk.cells[i];
        const Vec2 *points;
        size_t x = i % side, y = i / side;
        if (!cell || !tilemap_in_bounds(build->map, chunk.x + (int)x, chunk.y + (int)y) ||
            !tilemap_collision_polygon(build->map, cell, 0, &points)) {
            continue;
        }
        const TileMaterial *material;
        failure = tile_material(build, cell, &material);
        if (!failure && material->surface.enabled) {
            if (material->full) {
                full[i] = material->surface;
            } else {
                failure = tile_polygons(build, &body, material->surface, cell, (Vec2){(double)x, (double)y});
            }
        }
    }
    if (!failure) {
        failure = merge_chunk(build, &body, full);
    }
    return finish_body(build->io, &body, failure, result);
}

static Vec2 rotate(Vec2 point, Vec2 rotation)
{
    return (Vec2){rotation.x * point.x - rotation.y * point.y,
                  rotation.y * point.x + rotation.x * point.y};
}

static Vec2 object_delta(const CollisionBuild *build, Vec2 point)
{
    if (tilemap_projection(build->map) == TILEMAP_ORTHOGONAL) {
        return point;
    }
    return cell_delta(build, (Vec2){point.x / build->tile_size.y, point.y / build->tile_size.y});
}

static Vec2 authored_object_delta(const CollisionBuild *build, Vec2 point)
{
    if (tilemap_projection(build->map) == TILEMAP_ORTHOGONAL) {
        return point;
    }
    double horizontal = point.x * build->tile_size.y / build->tile_size.x;
    return (Vec2){point.y + horizontal, point.y - horizontal};
}

static const char *object_points(CollisionBuild *build, StaticBody *body, Surface surface, Value vertices,
                                Vec2 rotation, bool polyline)
{
    size_t count;
    if (!tile_json_count(build->io, vertices, TILEMAP_COLLISION_POINTS, &count) || count < (polyline ? 2u : 3u)) {
        return "Tiled collision point count is outside the supported range";
    }
    Vec2 points[TILEMAP_COLLISION_POINTS];
    for (size_t i = 0; i < count; ++i) {
        Value point = tile_json_at(build->io, vertices, i);
        if (point.kind != VALUE_VEC2) {
            return "invalid Tiled collision point";
        }
        points[i] = object_delta(build, rotate(authored_object_delta(build, point.as.vec2), rotation));
    }
    if (!polyline) {
        return static_polygon(body, surface, points, count);
    }
    for (size_t i = 1; i < count; ++i) {
        const char *failure = static_shape(body, surface, (PhysicsShapeOptions){
            .kind = PHYSICS_LINE, .center = points[i - 1], .size = points[i],
        });
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *object_extent(CollisionBuild *build, StaticBody *body, Surface surface, Vec2 size,
                                 double degrees, Vec2 rotation, bool ellipse)
{
    if (!(size.x > 0 && size.y > 0)) {
        return "Tiled collision objects need positive dimensions";
    }
    Vec2 center = rotate((Vec2){size.x * 0.5, size.y * 0.5}, rotation);
    if (tilemap_projection(build->map) == TILEMAP_ORTHOGONAL) {
        if (!ellipse) {
            return static_shape(body, surface, (PhysicsShapeOptions){
                .kind = PHYSICS_RECT, .size = size, .center = center, .angle = degrees,
            });
        }
        if (size.x == size.y) {
            return static_shape(body, surface, (PhysicsShapeOptions){
                .kind = PHYSICS_CIRCLE, .center = center, .radius = size.x * 0.5,
            });
        }
    }
    Vec2 points[16] = {{0, 0}, {size.x, 0}, size, {0, size.y}};
    size_t count = 4;
    if (ellipse) {
        count = sizeof points / sizeof *points;
        for (size_t i = 0; i < count; ++i) {
            double angle = 6.2831853071795864769 * (double)i / (double)count;
            points[i] = (Vec2){(1 + cos(angle)) * size.x * 0.5, (1 + sin(angle)) * size.y * 0.5};
        }
    }
    for (size_t i = 0; i < count; ++i) {
        points[i] = object_delta(build, rotate(points[i], rotation));
    }
    return static_polygon(body, surface, points, count);
}

static const char *object_tile(CollisionBuild *build, StaticBody *body, Value object, Vec2 rotation)
{
    TileImport *io = build->io;
    Value reference = tile_json_get(io, object, "tile");
    int64_t id;
    if (!tile_json_int(io, reference, "gid", 0, 1, TILEMAP_CELL_ID, &id)) {
        return "invalid Tiled collision tile ID";
    }
    uint32_t gid = (uint32_t)id;
    uint32_t cell = tilemap_tile_for_gid(tilemap_tileset_for_gid(build->map, gid), gid);
    const Vec2 *vertices;
    if (!cell || !tilemap_collision_polygon(build->map, cell, 0, &vertices)) {
        return NULL;
    }
    const TileMaterial *material;
    const char *failure = tile_material(build, cell, &material);
    if (failure) {
        return failure;
    }
    Surface surface = material->surface;
    if (!read_surface(io, tile_json_get(io, object, "fields"), &surface)) {
        return "invalid collision material on Tiled tile object";
    }
    if (!surface.enabled) {
        return NULL;
    }
    if (tile_json_get(io, reference, "flip_x").as.boolean) {
        cell |= TILEMAP_CELL_FLIP_X;
    }
    if (tile_json_get(io, reference, "flip_y").as.boolean) {
        cell |= TILEMAP_CELL_FLIP_Y;
    }
    if (tile_json_get(io, reference, "diagonal").as.boolean) {
        cell |= TILEMAP_CELL_DIAGONAL;
    }
    Vec2 size = tile_json_get(io, object, "size").as.vec2;
    Vec2 pivot = tile_json_get(io, object, "pivot").as.vec2;
    if (!(size.x > 0 && size.y > 0)) {
        return "Tiled collision tile objects need positive dimensions";
    }
    size_t count;
    for (size_t i = 0; (count = tilemap_collision_polygon(build->map, cell, i, &vertices)) != 0; ++i) {
        Vec2 points[TILEMAP_COLLISION_POINTS];
        for (size_t j = 0; j < count; ++j) {
            Vec2 point = tilemap_transform_cell_point(cell, vertices[j]);
            points[j] = rotate((Vec2){(point.x - pivot.x) * size.x, (point.y - pivot.y) * size.y}, rotation);
        }
        failure = static_polygon(body, surface, points, count);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

static const char *build_object(CollisionBuild *build, Value object, Value *result)
{
    TileImport *io = build->io;
    TileEntityKind kind = (TileEntityKind)tile_json_get(io, object, "kind").as.enumeration.integer;
    *result = nil;
    if (kind == TILE_ENTITY_TEXT || kind == TILE_ENTITY_POINT || kind == TILE_ENTITY_ENTITY) {
        return NULL;
    }
    Surface surface = build->layer;
    if (kind != TILE_ENTITY_TILE && !read_surface(io, tile_json_get(io, object, "fields"), &surface)) {
        return "invalid collision material on Tiled object";
    }
    if (!surface.enabled) {
        return NULL;
    }
    Vec2 position = tile_json_get(io, object, "position").as.vec2;
    StaticBody body = {.world = build->world, .position = plus(position, build->collision->position)};
    double degrees = tile_json_get(io, object, "rotation").as.decimal;
    double angle = fmod(degrees, 360) * 0.01745329251994329577;
    Vec2 rotation = {cos(angle), sin(angle)};
    const char *failure;
    if (kind == TILE_ENTITY_TILE) {
        failure = object_tile(build, &body, object, rotation);
    } else if (kind == TILE_ENTITY_POLYGON || kind == TILE_ENTITY_POLYLINE) {
        failure = object_points(build, &body, surface, tile_json_get(io, object, "points"), rotation,
                                kind == TILE_ENTITY_POLYLINE);
    } else {
        Vec2 size = tile_json_get(io, object, "size").as.vec2;
        failure = object_extent(build, &body, surface, size, degrees, rotation, kind == TILE_ENTITY_ELLIPSE);
    }
    return finish_body(io, &body, failure, result);
}

static const char *append_body(TileImport *io, Value group, Value body)
{
    HeapStatus status = heap_array_add(io->heap, group, body, true);
    if (status != HEAP_OK) {
        heap_free(io->heap, body);
    }
    return heap_error(status);
}

static const char *build_objects(CollisionBuild *build, Value group)
{
    const TileLayerSource *layer = tilemap_layer_source(build->map, build->layer_index);
    if (!layer || tilemap_level_info(build->map)->format != TILE_IMPORT_TILED || layer->kind != TILE_LAYER_ENTITIES ||
        !build->layer.enabled) {
        return NULL;
    }
    TileImport *io = build->io;
    Value objects;
    const char *failure = tile_import_entities(io, build->map, build->layer_index, false, &objects);
    if (failure) {
        return failure;
    }
    size_t count;
    failure = heap_error(heap_count(io->heap, objects, &count));
    for (size_t i = 0; !failure && i < count; ++i) {
        Value body;
        failure = build_object(build, tile_json_at(io, objects, i), &body);
        if (!failure && body.kind != VALUE_NIL) {
            failure = append_body(io, group, body);
        }
    }
    heap_free(io->heap, objects);
    return failure;
}

static const char *build_collision(CollisionBuild *build, CollisionLayout *layout, Value *bodies)
{
    TileImport *io = build->io;
    size_t count = tilemap_chunk_count(build->map, build->layer_index);
    const char *failure = heap_error(heap_make_array(io->heap, TYPE_PHYSICS_BODY, 0, io->frame, io->site, bodies));
    if (failure) {
        return failure;
    }
    layout->layer_offset = build->offset;
    if (count && !reserve(&layout->origins, &layout->capacity, count, sizeof *layout->origins)) {
        heap_free(io->heap, *bodies);
        return "out of memory storing collision chunks";
    }
    failure = heap_error(heap_array_reserve(io->heap, *bodies, count));
    for (size_t i = 0; i < count && !failure; ++i) {
        TileChunkView chunk = tilemap_chunk_at(build->map, build->layer_index, i);
        Value body;
        failure = build_chunk(build, chunk, &body);
        if (!failure && body.kind != VALUE_NIL) {
            failure = append_body(io, *bodies, body);
            if (!failure) {
                layout->origins[layout->count++] = (ChunkOrigin){chunk.x, chunk.y};
            }
        }
    }
    if (!failure) {
        failure = build_objects(build, *bodies);
    }
    if (failure) {
        heap_free(io->heap, *bodies);
    }
    return failure;
}

const char *tile_collision_create(TileImport *io, Value map, Value world, uint64_t layer_id,
                                  Vec2 position, Value material, Value values, Value *result)
{
    if (!layer_id) {
        return "tilemap layer does not exist";
    }
    TileCollision *collision = calloc(1, sizeof *collision);
    if (!collision) {
        return "out of memory creating tile collision";
    }
    collision->map = heap_borrow(map);
    collision->world = heap_borrow(world);
    collision->layer_id = layer_id;
    collision->position = position;
    collision->defaults = (Surface){.layer = 1, .mask = -1, .friction = 0.6, .enabled = true};
    if (!(fabs(position.x) <= 1e9 && fabs(position.y) <= 1e9)) {
        tile_collision_destroy(collision);
        return "tile collision position is outside the supported range";
    }
    if ((material.kind != VALUE_NIL && material.kind != VALUE_DICT) || !read_surface(io, material, &collision->defaults)) {
        tile_collision_destroy(collision);
        return "invalid collision material dictionary";
    }
    if (values.kind == VALUE_NIL) {
        for (size_t i = 0; i < sizeof collision->values / sizeof *collision->values; ++i) {
            collision->values[i] = true;
        }
    } else {
        size_t count;
        if (!tile_json_count(io, values, 255, &count)) {
            tile_collision_destroy(collision);
            return "IntGrid collision values must be an array of up to 255 integers";
        }
        for (size_t i = 0; i < count; ++i) {
            int64_t value;
            if (!value_as_integer(tile_json_at(io, values, i), &value) || value < 1 || value > 255) {
                tile_collision_destroy(collision);
                return "IntGrid collision values must be in 1..255";
            }
            collision->values[value] = true;
        }
    }
    CollisionBuild build = {0};
    const char *failure = build_context(io, collision, &build);
    if (!failure && values.kind != VALUE_NIL &&
        tilemap_layer_source(build.map, build.layer_index)->kind != TILE_LAYER_INT_GRID) {
        failure = "collision values apply only to an LDtk IntGrid layer";
    }
    Value bodies;
    if (!failure) {
        failure = build_collision(&build, &collision->layout, &bodies);
        if (!failure) {
            failure = heap_error(heap_make_tile_collision(io->heap, collision, bodies, io->frame, io->site, result));
            if (failure) {
                heap_free(io->heap, bodies);
            }
        }
    }
    if (failure) {
        tile_collision_destroy(collision);
    }
    return failure;
}

static size_t chunk_index(const CollisionLayout *layout, TileChunkView chunk)
{
    size_t first = 0, last = layout->count;
    while (first < last) {
        size_t middle = first + (last - first) / 2;
        ChunkOrigin origin = layout->origins[middle];
        if (origin.y < chunk.y || (origin.y == chunk.y && origin.x < chunk.x)) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }
    return first;
}

static const char *replace_chunk(CollisionBuild *build, CollisionLayout *layout, Value bodies, TileChunkView chunk)
{
    Heap *heap = build->io->heap;
    size_t index = chunk_index(layout, chunk);
    bool present = index < layout->count && layout->origins[index].x == chunk.x && layout->origins[index].y == chunk.y;
    Value body;
    const char *failure = build_chunk(build, chunk, &body);
    if (failure) {
        return failure;
    }
    if (present && body.kind != VALUE_NIL) {
        failure = heap_error(heap_array_set(heap, bodies, index, body));
        if (failure) {
            heap_free(heap, body);
        }
        return failure;
    }
    if (body.kind == VALUE_NIL) {
        if (present) {
            Value previous;
            failure = heap_error(heap_array_remove(heap, bodies, index, build->io->frame, &previous));
            if (!failure) {
                heap_free(heap, previous);
                --layout->count;
                memmove(layout->origins + index, layout->origins + index + 1,
                        (layout->count - index) * sizeof *layout->origins);
            }
        }
        return failure;
    }
    if (!reserve(&layout->origins, &layout->capacity, layout->count + 1, sizeof *layout->origins)) {
        heap_free(heap, body);
        return "out of memory storing collision chunk";
    }
    size_t count;
    heap_count(heap, bodies, &count);
    failure = append_body(build->io, bodies, body);
    if (failure) {
        return failure;
    }
    // Keep the chunk bodies in coordinate order, ahead of the object bodies.
    for (size_t i = count; i > index; --i) {
        heap_array_swap(heap, bodies, i, i - 1);
    }
    memmove(layout->origins + index + 1, layout->origins + index, (layout->count - index) * sizeof *layout->origins);
    layout->origins[index] = (ChunkOrigin){chunk.x, chunk.y};
    ++layout->count;
    return NULL;
}

const char *tile_collision_update(TileImport *io, Value owner, Value cell)
{
    TileCollision *collision;
    Value bodies;
    const char *failure = heap_error(heap_get_tile_collision(io->heap, owner, &collision, &bodies));
    if (failure) {
        return failure;
    }
    CollisionBuild build = {0};
    failure = build_context(io, collision, &build);
    if (failure) {
        return failure;
    }
    if (cell.kind != VALUE_NIL && cell.kind != VALUE_VEC2) {
        return "collision update needs a tile coordinate or nil";
    }
    if (cell.kind == VALUE_NIL || build.layer_index < 0) {
        CollisionLayout layout = {0};
        Value replacement;
        failure = build_collision(&build, &layout, &replacement);
        if (!failure) {
            failure = heap_error(heap_set_tile_collision_bodies(io->heap, owner, replacement));
            if (!failure) {
                free(collision->layout.origins);
                collision->layout = layout;
                return NULL;
            }
            heap_free(io->heap, replacement);
        }
        free(layout.origins);
        return failure;
    }
    Vec2 tile = cell.as.vec2;
    if (!(tile.x >= -TILEMAP_COORDINATE_LIMIT && tile.x < TILEMAP_COORDINATE_LIMIT &&
          tile.y >= -TILEMAP_COORDINATE_LIMIT && tile.y < TILEMAP_COORDINATE_LIMIT) ||
        floor(tile.x) != tile.x || floor(tile.y) != tile.y || !tilemap_in_bounds(build.map, (int)tile.x, (int)tile.y)) {
        return "collision update tile is outside the map or is fractional";
    }
    if (!vector_equal(build.offset, collision->layout.layer_offset)) {
        return "update the whole collision after changing the layer offset";
    }
    TileChunkView chunk = tilemap_chunk_for_cell(build.map, build.layer_index, (int)tile.x, (int)tile.y);
    return replace_chunk(&build, &collision->layout, bodies, chunk);
}
