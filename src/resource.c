#include "resource.h"

#include "camera.h"
#include "checked_binary.h"
#include "font_internal.h"
#include "game_value.h"
#include "particles.h"
#include "pathfinding.h"
#include "physics.h"
#include "spatial.h"
#include "preload.h"
#include "tilemap.h"

bool resource_valid(Heap *heap, Audio *audio, Value value)
{
    switch (value.kind) {
    case VALUE_VOICE:
        return audio_voice_alive(audio, value.as.object.handle);
    case VALUE_PHYSICS_BODY: {
        if (!heap_reference_live(heap, value)) {
            return false;
        }
        PhysicsBody *body;
        return heap_get_physics_body(heap, value, &body) == HEAP_OK && physics_body_is_live(body);
    }
    case VALUE_IMAGE: case VALUE_CANVAS: case VALUE_FONT: case VALUE_SOUND:
    case VALUE_ANIMATION: case VALUE_ANIMATOR: case VALUE_TILEMAP: case VALUE_CAMERA:
    case VALUE_PHYSICS_WORLD: case VALUE_PARTICLE_EMITTER: case VALUE_PATH_GRID: case VALUE_UI_NODE:
    case VALUE_UI_THEME: case VALUE_CHECKED_BINARY: case VALUE_SPATIAL_INDEX: case VALUE_PRELOAD_BATCH:
        return heap_reference_live(heap, value);
    default:
        return false;
    }
}

static Value vector(Vec2 value)
{
    return value_vec2(value.x, value.y);
}

static Value decimal(double value)
{
    return (Value){VALUE_FLOAT, {.decimal = value}};
}

static Value enumeration(Type type, int64_t value)
{
    return (Value){VALUE_ENUM, {.enumeration = {type, value}}};
}

bool resource_info(Heap *heap, Audio *audio, Value value, ResourceInfo *info)
{
    if (!resource_valid(heap, audio, value)) {
        return false;
    }
    const Value nil = {.kind = VALUE_NIL};
    switch (value.kind) {
    case VALUE_PRELOAD_BATCH: {
        PreloadBatch *batch;
        heap_get_preload_batch(heap, value, &batch);
        PreloadProgress progress = preload_progress(batch);
        *info = (ResourceInfo){{
            {"total", value_integer((int64_t)progress.total)},
            {"completed", value_integer((int64_t)progress.completed)},
            {"failed", value_integer((int64_t)progress.failed)},
        }};
        return true;
    }
    case VALUE_SPATIAL_INDEX: {
        SpatialIndex *index;
        heap_get_spatial_index(heap, value, &index);
        *info = (ResourceInfo){{
            {"count", value_integer((int64_t)spatial_count(index))},
            {"bytes", value_integer((int64_t)spatial_storage_size(index))},
        }};
        return true;
    }
    case VALUE_CHECKED_BINARY: {
        CheckedBinary *buffer;
        heap_get_checked_binary(heap, value, &buffer);
        *info = (ResourceInfo){{
            {"size", value_integer((int64_t)checked_binary_size(buffer))},
            {"runs", value_integer((int64_t)checked_binary_runs(buffer))},
        }};
        return true;
    }
    case VALUE_IMAGE: {
        Image *image;
        heap_get_image(heap, value, &image);
        ImageView view = image_view(image);
        *info = (ResourceInfo){{
            {"size", value_vec2(view.width, view.height)},
            {"backing_references", value_integer((int64_t)image_backing_references(image))},
        }};
        return true;
    }
    case VALUE_CANVAS: {
        Canvas *canvas;
        heap_get_canvas(heap, value, &canvas);
        *info = (ResourceInfo){{
            {"size", vector(canvas_size(canvas))}, {"linear", value_bool(canvas_linear(canvas))},
        }};
        return true;
    }
    case VALUE_FONT: {
        Font *font;
        heap_get_font(heap, value, &font);
        *info = (ResourceInfo){{
            {"bitmap", value_bool(font->primary->bitmap != NULL)},
            {"default_size", decimal(font_size(font, 0))},
            {"fallback_count", value_integer((int64_t)font->fallback_count)},
        }};
        return true;
    }
    case VALUE_SOUND: {
        Sound *sound;
        heap_get_sound(heap, value, &sound);
        *info = (ResourceInfo){{
            {"duration", decimal(audio_sound_length(sound))},
            {"streaming", value_bool(audio_sound_streaming(sound))},
            {"backing_references", value_integer((int64_t)audio_sound_backing_references(sound))},
        }};
        return true;
    }
    case VALUE_VOICE: {
        ObjectHandle handle = value.as.object.handle;
        double cursor;
        Text bus;
        if (audio_voice_bus(audio, handle, &bus)) {
            return false;
        }
        bool has_cursor = !audio_voice_cursor(audio, handle, &cursor);
        *info = (ResourceInfo){{
            {"playing", value_bool(audio_voice_playing(audio, handle))},
            {"cursor", has_cursor ? decimal(cursor) : nil}, {"bus", value_string(bus)},
        }};
        return true;
    }
    case VALUE_ANIMATION: {
        AnimationDef *animation;
        heap_get_animation(heap, value, &animation);
        *info = (ResourceInfo){{
            {"sheet_size", vector(animation_sheet_size(animation))},
            {"clip_count", value_integer((int64_t)animation_clip_count(animation))},
        }};
        return true;
    }
    case VALUE_ANIMATOR: {
        Animator *player;
        heap_get_animator(heap, value, &player);
        AnimationState state = animation_state(player);
        Text clip = animation_current_clip(player);
        int64_t frame;
        bool has_frame = animation_frame(player, false, &frame);
        double progress;
        bool has_progress = animation_progress(player, &progress);
        *info = (ResourceInfo){{
            {"clip", clip.length ? value_string(clip) : nil}, {"frame", has_frame ? value_integer(frame) : nil},
            {"progress", has_progress ? decimal(progress) : nil},
            {"playing", value_bool(state == ANIMATION_PLAYING)}, {"paused", value_bool(state == ANIMATION_PAUSED)},
        }};
        return true;
    }
    case VALUE_TILEMAP: {
        Tilemap *map;
        heap_get_tilemap(heap, value, &map);
        *info = (ResourceInfo){{
            {"size", vector(tilemap_size(map))}, {"tile_size", vector(tilemap_tile_size(map))},
            {"pixel_size", vector(tilemap_pixel_size(map))},
            {"projection", enumeration(TYPE_TILEMAP_PROJECTION, tilemap_projection(map))},
            {"layer_count", value_integer((int64_t)tilemap_layer_count(map))},
            {"tile_count", value_integer((int64_t)tilemap_tile_count(map))},
        }};
        return true;
    }
    case VALUE_CAMERA: {
        Camera *camera;
        heap_get_camera(heap, value, &camera);
        *info = (ResourceInfo){{
            {"position", vector(camera->position)}, {"target", vector(camera->target)},
            {"offset", vector(camera->offset)}, {"zoom", decimal(camera->zoom)},
            {"rotation", decimal(camera->rotation)}, {"smoothing", decimal(camera->smoothing)},
            {"pixel_snap", value_bool(camera->pixel_snap)},
            {"bounds", camera->bounded ? (Value){VALUE_RECT, {.rect = camera->bounds}} : nil},
        }};
        return true;
    }
    case VALUE_PHYSICS_WORLD: {
        PhysicsWorld *world;
        heap_get_physics_world(heap, value, &world);
        PhysicsWorldInfo physics;
        if (!physics_world_info(world, &physics)) {
            return false;
        }
        *info = (ResourceInfo){{
            {"gravity", vector(physics.gravity)}, {"pixels_per_meter", decimal(physics.pixels_per_meter)},
            {"body_count", value_integer(physics.body_count)}, {"automatic", value_bool(physics.automatic)},
        }};
        return true;
    }
    case VALUE_PHYSICS_BODY: {
        PhysicsBody *body;
        heap_get_physics_body(heap, value, &body);
        Vec2 position, velocity;
        double rotation, mass;
        if (physics_body_vector(body, PHYSICS_POSITION, &position, false) ||
            physics_body_vector(body, PHYSICS_VELOCITY, &velocity, false) ||
            physics_body_scalar(body, PHYSICS_ROTATION, &rotation, false) ||
            physics_body_scalar(body, PHYSICS_MASS, &mass, false)) {
            return false;
        }
        *info = (ResourceInfo){{
            {"body_type", enumeration(TYPE_PHYSICS_BODY_KIND, physics_body_kind(body))},
            {"position", vector(position)}, {"velocity", vector(velocity)},
            {"rotation", decimal(rotation)}, {"mass", decimal(mass)},
        }};
        return true;
    }
    case VALUE_PARTICLE_EMITTER: {
        ParticleEmitter *emitter;
        heap_get_particle_emitter(heap, value, &emitter);
        *info = (ResourceInfo){{
            {"position", vector(particles_position(emitter))}, {"emitting", value_bool(particles_emitting(emitter))},
            {"count", value_integer((int64_t)particles_count(emitter))},
            {"capacity", value_integer((int64_t)particles_capacity(emitter))},
        }};
        return true;
    }
    case VALUE_PATH_GRID: {
        PathGrid *grid;
        heap_get_path_grid(heap, value, &grid);
        bool diagonals;
        PathCorners corners;
        path_grid_movement(grid, &diagonals, &corners);
        *info = (ResourceInfo){{
            {"size", vector(path_grid_size(grid))}, {"origin", vector(path_grid_origin(grid))},
            {"diagonals", value_bool(diagonals)}, {"corners", enumeration(TYPE_PATH_CORNERS, corners)},
        }};
        return true;
    }
    case VALUE_UI_NODE: {
        UiNode *node;
        heap_get_ui(heap, value, &node);
        UiStyle style = ui_style(node);
        *info = (ResourceInfo){{
            {"control", enumeration(TYPE_UI_CONTROL, ui_kind(node))}, {"name", value_string(ui_name(node))},
            {"bounds", {VALUE_RECT, {.rect = ui_bounds(node)}}},
            {"child_count", value_integer((int64_t)(ui_kind(node) == UI_FILEDIALOG ? ui_public_child_count(node) : ui_child_count(node)))},
            {"visible", value_bool(style.visible)}, {"enabled", value_bool(style.enabled)},
        }};
        return true;
    }
    case VALUE_UI_THEME: {
        UiThemeResource *theme;
        heap_get_ui_theme(heap, value, &theme);
        *info = (ResourceInfo){{{"rule_count", value_integer((int64_t)ui_theme_rule_count(theme))}}};
        return true;
    }
    default:
        return false;
    }
}
