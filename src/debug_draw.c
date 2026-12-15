#include "debug_draw.h"

#include "draw_geometry.h"
#include "pathfinding.h"

#include <math.h>

const char *debug_draw_camera(Graphics *graphics, const Camera *camera, Vec2 size, uint32_t color)
{
    CameraTransform view;
    if (!camera_transform(camera, size, &view)) {
        return "invalid camera viewport dimensions";
    }
    Vec2 corners[] = {{0, 0}, {size.x, 0}, size, {0, size.y}};
    for (size_t i = 0; i < 4; ++i) {
        corners[i] = camera_screen_to_world(&view, corners[i]);
    }
    const char *failure = draw_outline(graphics, corners, 4, color);
    if (!failure && camera->bounded) {
        failure = draw_rect(graphics, camera->bounds, false, 1, color);
    }
    return failure;
}

static Vec2 grid_world(const NavigationOverlay *options, Vec2 cell)
{
    if (options->projection == TILEMAP_ISOMETRIC) {
        cell = (Vec2){(cell.x - cell.y) / 2, (cell.x + cell.y) / 2};
    }
    return (Vec2){options->position.x + cell.x * options->cell_size.x,
                  options->position.y + cell.y * options->cell_size.y};
}

static Vec2 world_grid(const NavigationOverlay *options, Vec2 world)
{
    double x = (world.x - options->position.x) / options->cell_size.x;
    double y = (world.y - options->position.y) / options->cell_size.y;
    return options->projection == TILEMAP_ISOMETRIC ? (Vec2){y + x, y - x} : (Vec2){x, y};
}

static const char *draw_grid_cell(Graphics *graphics, const NavigationOverlay *options, Vec2 cell, uint32_t color)
{
    Vec2 a = grid_world(options, cell), b = grid_world(options, (Vec2){cell.x + 1, cell.y});
    Vec2 c = grid_world(options, (Vec2){cell.x + 1, cell.y + 1}), d = grid_world(options, (Vec2){cell.x, cell.y + 1});
    Vec2 triangles[] = {a, b, c, a, c, d};
    return graphics_triangles(graphics, triangles, sizeof triangles / sizeof *triangles, color);
}

const char *debug_draw_navigation(Graphics *graphics, const CameraTransform *camera, const PathGrid *grid,
                                  const NavigationOverlay *options)
{
    if (!(options->cell_size.x >= 1e-6 && options->cell_size.x <= 1e6 &&
          options->cell_size.y >= 1e-6 && options->cell_size.y <= 1e6) ||
        !isfinite(options->position.x) || !isfinite(options->position.y)) {
        return "invalid navigation overlay cell size or position";
    }
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return "navigation drawing requires a window or canvas target";
    }
    Vec2 origin = path_grid_origin(grid);
    NavigationOverlay positioned = *options;
    positioned.position = grid_world(options, origin);
    Rect visible = camera_world_bounds(camera, size);
    Vec2 view_corners[] = {{visible.x, visible.y}, {visible.x + visible.width, visible.y},
                          {visible.x, visible.y + visible.height},
                          {visible.x + visible.width, visible.y + visible.height}};
    Vec2 minimum = world_grid(&positioned, view_corners[0]), maximum = minimum;
    for (size_t i = 1; i < 4; ++i) {
        Vec2 point = world_grid(&positioned, view_corners[i]);
        minimum = (Vec2){fmin(minimum.x, point.x), fmin(minimum.y, point.y)};
        maximum = (Vec2){fmax(maximum.x, point.x), fmax(maximum.y, point.y)};
    }
    Vec2 cells = path_grid_size(grid);
    int left = (int)fmax(0, fmin(cells.x, floor(minimum.x)));
    int top = (int)fmax(0, fmin(cells.y, floor(minimum.y)));
    int right = (int)fmax(0, fmin(cells.x, ceil(maximum.x)));
    int bottom = (int)fmax(0, fmin(cells.y, ceil(maximum.y)));
    if (left >= right || top >= bottom) {
        return NULL;
    }
    const char *failure = NULL;
    if ((options->blocked | options->weighted) & 255u) {
        for (int y = top; y < bottom && !failure; ++y) {
            for (int x = left; x < right && !failure; ++x) {
                Vec2 cell = {x, y};
                bool blocked;
                double weight;
                failure = path_grid_is_blocked(grid, cell, &blocked);
                if (!failure && !blocked) {
                    failure = path_grid_weight(grid, cell, &weight);
                }
                if (!failure) {
                    uint32_t color = blocked ? options->blocked : weight != 1 ? options->weighted : 0;
                    if (color & 255u) {
                        failure = draw_grid_cell(graphics, &positioned, cell, color);
                    }
                }
            }
        }
    }
    if (options->lines & 255u) {
        for (int x = left; x <= right && !failure; ++x) {
            failure = draw_line(graphics, grid_world(&positioned, (Vec2){x, top}),
                                grid_world(&positioned, (Vec2){x, bottom}), 1, options->lines);
        }
        for (int y = top; y <= bottom && !failure; ++y) {
            failure = draw_line(graphics, grid_world(&positioned, (Vec2){left, y}),
                                grid_world(&positioned, (Vec2){right, y}), 1, options->lines);
        }
    }
    return failure;
}

static HeapStatus entity_field(Heap *heap, Value entity, const char *name, Value *value)
{
    return heap_dict_get(heap, entity, value_string(text_from_cstr(name)), value);
}

static Vec2 rotate_at(Vec2 position, Vec2 local, double cosine, double sine)
{
    return (Vec2){position.x + local.x * cosine - local.y * sine, position.y + local.x * sine + local.y * cosine};
}

static const char *draw_entity(Heap *heap, Graphics *graphics, Value entity, Vec2 offset, uint32_t color)
{
    Value position, size, pivot, rotation, points;
    HeapStatus status = entity_field(heap, entity, "position", &position);
    if (status == HEAP_OK) { status = entity_field(heap, entity, "size", &size); }
    if (status == HEAP_OK) { status = entity_field(heap, entity, "pivot", &pivot); }
    if (status == HEAP_OK) { status = entity_field(heap, entity, "rotation", &rotation); }
    if (status == HEAP_OK) { status = entity_field(heap, entity, "points", &points); }
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    Value angle;
    if (position.kind != VALUE_VEC2 || size.kind != VALUE_VEC2 || pivot.kind != VALUE_VEC2 ||
        value_coerce(rotation, TYPE_FLOAT, &angle) || !isfinite(angle.as.decimal) ||
        size.as.vec2.x < 0 || size.as.vec2.y < 0) {
        return "expected normalized entity position, size, pivot, and rotation";
    }
    Vec2 anchor = {position.as.vec2.x + offset.x, position.as.vec2.y + offset.y};
    Vec2 extent = size.as.vec2, pin = pivot.as.vec2;
    double radians = fmod(angle.as.decimal, 360) * (3.14159265358979323846 / 180);
    double cosine = cos(radians), sine = sin(radians);
    const char *failure = NULL;
    if (extent.x > 0 || extent.y > 0) {
        double x = -pin.x * extent.x, y = -pin.y * extent.y;
        Vec2 corners[] = {{x, y}, {x + extent.x, y}, {x + extent.x, y + extent.y}, {x, y + extent.y}};
        for (size_t i = 0; i < 4; ++i) {
            corners[i] = rotate_at(anchor, corners[i], cosine, sine);
        }
        failure = draw_outline(graphics, corners, 4, color);
    } else if (points.kind == VALUE_ARRAY) {
        size_t count;
        status = heap_count(heap, points, &count);
        Rect bounds = {0};
        double max_x = 0, max_y = 0;
        for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
            Value vertex;
            status = heap_array_get(heap, points, i, &vertex);
            if (status != HEAP_OK || vertex.kind != VALUE_VEC2) {
                return "expected normalized entity points";
            }
            Vec2 point = rotate_at(anchor, vertex.as.vec2, cosine, sine);
            bounds.x = i ? fmin(bounds.x, point.x) : point.x;
            bounds.y = i ? fmin(bounds.y, point.y) : point.y;
            max_x = i ? fmax(max_x, point.x) : point.x;
            max_y = i ? fmax(max_y, point.y) : point.y;
        }
        if (status != HEAP_OK) {
            return heap_status_message(status);
        }
        if (count > 1) {
            bounds.width = max_x - bounds.x;
            bounds.height = max_y - bounds.y;
            failure = draw_rect(graphics, bounds, false, 1, color);
        }
    }
    if (!failure) {
        failure = draw_line(graphics, (Vec2){anchor.x - 3, anchor.y}, (Vec2){anchor.x + 3, anchor.y}, 1, color);
    }
    return failure ? failure :
        draw_line(graphics, (Vec2){anchor.x, anchor.y - 3}, (Vec2){anchor.x, anchor.y + 3}, 1, color);
}

const char *debug_draw_entities(Heap *heap, Graphics *graphics, Value entities, Vec2 offset, uint32_t color)
{
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return "entity drawing requires a window or canvas target";
    }
    size_t count;
    HeapStatus status = heap_count(heap, entities, &count);
    for (size_t i = 0; status == HEAP_OK && i < count; ++i) {
        Value entity;
        status = heap_array_get(heap, entities, i, &entity);
        if (status == HEAP_OK) {
            const char *failure = draw_entity(heap, graphics, entity, offset, color);
            if (failure) {
                return failure;
            }
        }
    }
    return status == HEAP_OK ? NULL : heap_status_message(status);
}
