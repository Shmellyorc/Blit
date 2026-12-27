#include "animation.h"

#include <math.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum { ANIMATION_NOTICE_LIMIT = 8192, ANIMATION_TRANSITION_LIMIT = 65536 };

typedef struct {
    Image *image;
    int64_t cell;
    uint64_t duration, end;
    Value event;
    bool custom_duration;
} AnimationFrame;

typedef struct {
    Text name;
    AnimationFrame *frames;
    size_t count;
    uint64_t forward_duration;
    double fps;
    bool loop;
    bool tagged;
} AnimationClip;

struct AnimationDef {
    Image *sheet;
    AnimationClip *clips;
    size_t count;
    size_t capacity;
    size_t references;
    Animator *players;
    Vec2 intrinsic_size;
    bool editable;
    int width;
    int height;
    int columns;
    int rows;
};

struct Animator {
    AnimationSystem *system;
    AnimationDef *definition;
    Animator *previous;
    Animator *next;
    Animator *definition_previous;
    Animator *definition_next;
    void (*definition_changed)(void *);
    void *definition_context;
    ObjectHandle signals[2];
    size_t clip;
    size_t phase;
    long double position;
    long double synced;
    double speed;
    AnimationDirection direction;
    AnimationState state;
    bool loop;
    bool automatic;
    bool unscaled;
    bool scheduled;
};

static const AnimationClip *selected_clip(const Animator *player)
{
    return player->clip < player->definition->count ? player->definition->clips + player->clip : NULL;
}

const char *animation_create(const Image *sheet, int64_t width, int64_t height, AnimationDef **result)
{
    ImageView size = image_view(sheet);
    if ((width || height) && (width < 1 || height < 1 || width > size.width || height > size.height)) {
        return "animation frame must fit inside the sheet";
    }
    AnimationDef *definition = calloc(1, sizeof *definition);
    if (!definition) {
        return "out of memory creating animation definition";
    }
    const char *failure = image_clone(sheet, &definition->sheet);
    if (failure) {
        free(definition);
        return failure;
    }
    definition->width = (int)width;
    definition->height = (int)height;
    definition->columns = width ? size.width / definition->width : 0;
    definition->rows = height ? size.height / definition->height : 0;
    definition->references = 1;
    *result = definition;
    return NULL;
}

void animation_retain(AnimationDef *definition)
{
    ++definition->references;
}

static void destroy_clip(AnimationClip *clip)
{
    for (size_t i = 0; i < clip->count; ++i) {
        image_destroy(clip->frames[i].image);
        value_release(clip->frames[i].event);
    }
    free(clip->frames);
    free((char *)clip->name.data);
}

void animation_release(AnimationDef *definition)
{
    if (definition && --definition->references == 0) {
        for (size_t i = 0; i < definition->count; ++i) {
            destroy_clip(definition->clips + i);
        }
        free(definition->clips);
        image_destroy(definition->sheet);
        free(definition);
    }
}

static bool valid_clip_name(Text name)
{
    return name.length && name.length <= 128 && !memchr(name.data, '\0', name.length);
}

static size_t find_clip(const AnimationDef *definition, Text name)
{
    for (size_t i = 0; i < definition->count; ++i) {
        if (text_equal(definition->clips[i].name, name)) {
            return i;
        }
    }
    return definition->count;
}

static void notify_definition(AnimationDef *definition)
{
    Vec2 size = {0};
    for (size_t i = 0; i < definition->count; ++i) {
        const AnimationClip *clip = definition->clips + i;
        for (size_t j = 0; j < clip->count; ++j) {
            ImageView view = image_view(clip->frames[j].image);
            size.x = fmax(size.x, view.width);
            size.y = fmax(size.y, view.height);
        }
    }
    bool resized = size.x != definition->intrinsic_size.x || size.y != definition->intrinsic_size.y;
    definition->intrinsic_size = size;
    if (resized) {
        for (Animator *player = definition->players; player; player = player->definition_next)
            if (player->definition_changed) player->definition_changed(player->definition_context);
    }
}

static bool valid_frame_region(Rect region, ImageView size)
{
    return region.x >= 0 && region.y >= 0 && region.width > 0 && region.height > 0 &&
           region.width <= size.width - region.x && region.height <= size.height - region.y &&
           trunc(region.x) == region.x && trunc(region.y) == region.y &&
           trunc(region.width) == region.width && trunc(region.height) == region.height;
}

const char *animation_add(AnimationDef *definition, Text name, const AnimationFrameSpec *frames, size_t count, bool loop)
{
    if (!valid_clip_name(name)) {
        return "clip names must contain 1..128 bytes and no NUL";
    }
    if (find_clip(definition, name) != definition->count) {
        return "animation clip already exists";
    }
    if (!definition->sheet) return "sheet-cell clips require an animation created from a sheet";
    if (!count || count > ANIMATION_FRAME_LIMIT) {
        return "animation clip must contain 1..4096 frames";
    }
    if (definition->count == ANIMATION_CLIP_LIMIT ||
        !reserve(&definition->clips, &definition->capacity, definition->count + 1, sizeof *definition->clips)) {
        return "animation clip capacity exceeded";
    }
    char *copy = malloc(name.length);
    AnimationClip clip = {.frames = calloc(count, sizeof *clip.frames), .name = {copy, name.length}, .loop = loop, .fps = 12};
    if (!copy || !clip.frames) {
        destroy_clip(&clip);
        return "out of memory allocating animation clip";
    }
    memcpy(copy, name.data, name.length);
    int64_t cells = (int64_t)definition->columns * definition->rows;
    ImageView size = image_view(definition->sheet);
    const char *failure = NULL;
    for (size_t i = 0; i < count; ++i) {
        AnimationFrameSpec spec = frames[i];
        if ((!spec.irregular && (spec.cell < 0 || spec.cell >= cells)) ||
            !spec.duration || spec.duration >= UINT64_C(3600000000000) ||
            (spec.event.kind != VALUE_VOID && value_type(spec.event) != TYPE_STRING)) {
            failure = "clip frames need a valid sheet cell, a positive duration below one hour and an optional string event";
            break;
        }
        Rect region;
        if (spec.irregular) {
            region = spec.region;
            if (!valid_frame_region(region, size)) {
                failure = "clip frame rectangle must be integral and inside the sheet";
                break;
            }
        } else {
            int x = (int)(spec.cell % definition->columns) * definition->width;
            int y = (int)(spec.cell / definition->columns) * definition->height;
            region = (Rect){x, y, definition->width, definition->height};
        }
        Image *slice;
        failure = image_slice(definition->sheet, (int)region.x, (int)region.y, (int)region.width, (int)region.height, &slice);
        if (failure) {
            break;
        }
        value_retain(spec.event);
        clip.forward_duration += spec.duration;
        clip.frames[clip.count++] = (AnimationFrame){slice, spec.irregular ? -1 : spec.cell, spec.duration,
                                                    clip.forward_duration, spec.event, true};
        clip.tagged |= spec.event.kind != VALUE_VOID && value_string_text(spec.event).length != 0;
    }
    if (failure) {
        destroy_clip(&clip);
    } else {
        definition->clips[definition->count++] = clip;
        notify_definition(definition);
    }
    return failure;
}

bool animation_clip_index(const AnimationDef *definition, Text name, size_t *result)
{
    *result = name.length ? find_clip(definition, name) : 0;
    return *result < definition->count;
}

Vec2 animation_sheet_size(const AnimationDef *definition)
{
    if (!definition->sheet) return definition->intrinsic_size;
    ImageView image = image_view(definition->sheet);
    return (Vec2){image.width, image.height};
}

size_t animation_clip_count(const AnimationDef *definition)
{
    return definition->count;
}

Text animation_clip_name(const AnimationDef *definition, size_t clip)
{
    return clip < definition->count ? definition->clips[clip].name : (Text){0};
}

Image *animation_sample(const AnimationDef *definition, size_t index, double seconds)
{
    if (index >= definition->count) return NULL;
    const AnimationClip *clip = definition->clips + index;
    if (!clip->count) return NULL;
    long double time = (long double)seconds * 1e9L;
    if (time >= (long double)clip->forward_duration) {
        if (!clip->loop) {
            return clip->frames[clip->count - 1].image;
        }
        time = fmodl(time, (long double)clip->forward_duration);
    }
    size_t first = 0, last = clip->count - 1;
    while (first < last) {
        size_t middle = first + (last - first) / 2;
        if (time < (long double)clip->frames[middle].end) {
            last = middle;
        } else {
            first = middle + 1;
        }
    }
    return clip->frames[first].image;
}

static void link_active(Animator *player)
{
    if (player->scheduled || !player->automatic) return;
    player->previous = NULL;
    player->next = player->system->players;
    if (player->next) player->next->previous = player;
    player->system->players = player;
    player->scheduled = true;
}

static void unlink_active(Animator *player)
{
    if (!player->scheduled) return;
    if (player->previous) player->previous->next = player->next;
    else player->system->players = player->next;
    if (player->next) player->next->previous = player->previous;
    player->previous = player->next = NULL;
    player->scheduled = false;
}

static void set_state(Animator *player, AnimationState state)
{
    player->state = state;
    if (state == ANIMATION_PLAYING) link_active(player);
    else unlink_active(player);
}

static void link_definition(Animator *player)
{
    AnimationDef *definition = player->definition;
    player->definition_previous = NULL;
    player->definition_next = definition->players;
    if (definition->players) definition->players->definition_previous = player;
    definition->players = player;
    animation_retain(definition);
}

static void unlink_definition(Animator *player)
{
    AnimationDef *definition = player->definition;
    if (player->definition_previous) player->definition_previous->definition_next = player->definition_next;
    else definition->players = player->definition_next;
    if (player->definition_next) player->definition_next->definition_previous = player->definition_previous;
    player->definition_previous = player->definition_next = NULL;
    animation_release(definition);
}

static const char *editable_clip(const AnimationDef *definition, Text name, size_t *index)
{
    if (!definition->editable) return "animation editing requires a sequence definition";
    *index = find_clip(definition, name);
    return *index < definition->count ? NULL : "animation clip does not exist";
}

static const char *make_clip_name(AnimationClip *clip, Text name)
{
    if (!valid_clip_name(name)) return "clip names must contain 1..128 bytes and no NUL";
    char *copy = malloc(name.length);
    if (!copy) return "out of memory allocating animation clip name";
    memcpy(copy, name.data, name.length);
    clip->name = (Text){copy, name.length};
    return NULL;
}

static void select_index(Animator *player, size_t index, AnimationState state, const GameClock *clock)
{
    player->clip = index;
    player->phase = 0;
    player->position = 0;
    player->direction = ANIMATION_FORWARD;
    const AnimationClip *clip = selected_clip(player);
    player->loop = clip && clip->loop;
    if (clock) player->synced = game_clock_elapsed(clock, !player->unscaled);
    set_state(player, clip && clip->count ? state : ANIMATION_STOPPED);
}

static size_t initial_clip(const AnimationDef *definition)
{
    size_t index = find_clip(definition, text_from_cstr("default"));
    return index < definition->count ? index : definition->count ? 0 : SIZE_MAX;
}

const char *animation_sequence(AnimationDef **result)
{
    AnimationDef *definition = calloc(1, sizeof *definition);
    if (!definition) return "out of memory creating animation definition";
    definition->editable = true;
    definition->references = 1;
    const char *failure = animation_set_clip(definition, text_from_cstr("default"), NULL, 0, 8, true, NULL);
    if (failure) animation_release(definition);
    else *result = definition;
    return failure;
}

bool animation_editable(const AnimationDef *definition)
{
    return definition->editable;
}

const char *animation_set_clip(AnimationDef *definition, Text name, const AnimationImageSpec *frames,
                               size_t count, double fps, bool loop, const GameClock *clock)
{
    if (!definition->editable) return "animation editing requires a sequence definition";
    if (count > ANIMATION_FRAME_LIMIT) return "animation clip supports at most 4096 frames";
    uint64_t interval;
    if (!(fps > 0) || !game_clock_duration(1 / fps, &interval) || !interval || interval >= UINT64_C(3600000000000))
        return "animation FPS must yield a positive frame duration below one hour";
    size_t index = find_clip(definition, name);
    if (index == definition->count &&
        (index == ANIMATION_CLIP_LIMIT ||
         !reserve(&definition->clips, &definition->capacity, index + 1, sizeof *definition->clips)))
        return "animation clip capacity exceeded";
    AnimationClip clip = {.fps = fps, .loop = loop};
    const char *failure = make_clip_name(&clip, name);
    if (!failure && count && !(clip.frames = calloc(count, sizeof *clip.frames)))
        failure = "out of memory allocating animation frames";
    for (size_t i = 0; !failure && i < count; ++i) {
        const AnimationImageSpec *spec = frames + i;
        uint64_t duration = interval;
        if (!spec->image || (spec->has_region && !valid_frame_region(spec->region, image_view(spec->image))) ||
            (spec->duration != 0 && (!game_clock_duration(spec->duration, &duration) ||
                                    !duration || duration >= UINT64_C(3600000000000))) ||
            (spec->event.kind != VALUE_VOID && value_type(spec->event) != TYPE_STRING)) {
            failure = "animation frames need an image, an integral in-bounds region and a valid optional duration";
            break;
        }
        Image *image;
        if (spec->has_region) {
            Rect region = spec->region;
            failure = image_slice(spec->image, (int)region.x, (int)region.y, (int)region.width, (int)region.height, &image);
        } else {
            failure = image_clone(spec->image, &image);
        }
        if (failure) break;
        value_retain(spec->event);
        clip.forward_duration += duration;
        clip.frames[clip.count++] = (AnimationFrame){image, -1, duration, clip.forward_duration,
                                                    spec->event, spec->duration != 0};
        clip.tagged |= spec->event.kind != VALUE_VOID && value_string_text(spec->event).length != 0;
    }
    if (failure) {
        destroy_clip(&clip);
        return failure;
    }
    if (index == definition->count) ++definition->count;
    else destroy_clip(definition->clips + index);
    definition->clips[index] = clip;
    for (Animator *player = definition->players; player; player = player->definition_next) {
        if (player->clip == index) select_index(player, index, player->state, clock);
    }
    notify_definition(definition);
    return NULL;
}

const char *animation_rename_clip(AnimationDef *definition, Text name, Text replacement)
{
    size_t index;
    const char *failure = editable_clip(definition, name, &index);
    if (failure) return failure;
    if (text_equal(name, replacement)) return NULL;
    if (find_clip(definition, replacement) < definition->count) return "animation clip already exists";
    AnimationClip named = {0};
    failure = make_clip_name(&named, replacement);
    if (failure) return failure;
    free((char *)definition->clips[index].name.data);
    definition->clips[index].name = named.name;
    return NULL;
}

const char *animation_duplicate_clip(AnimationDef *definition, Text name, Text replacement)
{
    size_t index;
    const char *failure = editable_clip(definition, name, &index);
    if (failure) return failure;
    if (find_clip(definition, replacement) < definition->count) return "animation clip already exists";
    if (definition->count == ANIMATION_CLIP_LIMIT ||
        !reserve(&definition->clips, &definition->capacity, definition->count + 1, sizeof *definition->clips))
        return "animation clip capacity exceeded";
    const AnimationClip *source = definition->clips + index;
    AnimationClip clone = {.fps = source->fps, .loop = source->loop, .tagged = source->tagged,
                           .forward_duration = source->forward_duration};
    failure = make_clip_name(&clone, replacement);
    if (!failure && source->count && !(clone.frames = calloc(source->count, sizeof *clone.frames)))
        failure = "out of memory copying animation frames";
    for (size_t i = 0; !failure && i < source->count; ++i) {
        AnimationFrame frame = source->frames[i];
        failure = image_clone(frame.image, &frame.image);
        if (!failure) {
            value_retain(frame.event);
            clone.frames[clone.count++] = frame;
        }
    }
    if (failure) destroy_clip(&clone);
    else definition->clips[definition->count++] = clone;
    return failure;
}

const char *animation_delete_clip(AnimationDef *definition, Text name, const GameClock *clock)
{
    size_t index;
    const char *failure = editable_clip(definition, name, &index);
    if (failure) return failure;
    if (definition->count == 1) {
        AnimationClip empty = {.fps = 8, .loop = true};
        failure = make_clip_name(&empty, text_from_cstr("default"));
        if (failure) return failure;
        destroy_clip(definition->clips);
        definition->clips[0] = empty;
    } else {
        destroy_clip(definition->clips + index);
        --definition->count;
        memmove(definition->clips + index, definition->clips + index + 1,
                (definition->count - index) * sizeof *definition->clips);
    }
    for (Animator *player = definition->players; player; player = player->definition_next) {
        if (player->clip == index) select_index(player, initial_clip(definition), ANIMATION_STOPPED, clock);
        else if (player->clip > index && player->clip != SIZE_MAX) --player->clip;
    }
    notify_definition(definition);
    return NULL;
}

bool animation_clip_info(const AnimationDef *definition, size_t index, size_t *count, double *fps, bool *loop)
{
    if (index >= definition->count) return false;
    const AnimationClip *clip = definition->clips + index;
    *count = clip->count;
    *fps = clip->fps;
    *loop = clip->loop;
    return true;
}

bool animation_clip_duration(const AnimationDef *definition, Text name, double *seconds)
{
    size_t index;
    if (!animation_clip_index(definition, name, &index)) return false;
    *seconds = (double)definition->clips[index].forward_duration / 1.0e9;
    return true;
}

bool animation_clip_frame(const AnimationDef *definition, size_t clip, size_t index, AnimationImageSpec *result)
{
    if (clip >= definition->count || index >= definition->clips[clip].count) return false;
    const AnimationFrame *frame = definition->clips[clip].frames + index;
    *result = (AnimationImageSpec){.image = frame->image, .event = frame->event,
        .duration = frame->custom_duration ? frame->duration / 1.0e9 : 0};
    return true;
}

Vec2 animation_intrinsic_size(const AnimationDef *definition)
{
    return definition->intrinsic_size;
}

static bool pixel_pair(Vec2 value, double minimum)
{
    return value.x >= minimum && value.y >= minimum &&
           value.x <= INT_MAX && value.y <= INT_MAX &&
           trunc(value.x) == value.x && trunc(value.y) == value.y;
}

const char *animation_grid_regions(Vec2 image, Vec2 cell, Vec2 offset, Vec2 spacing, Rect *regions, size_t *count)
{
    *count = 0;
    if (!pixel_pair(image, 1) || !pixel_pair(cell, 1) || !pixel_pair(offset, 0) || !pixel_pair(spacing, 0))
        return "animation grid needs positive integral image and cell sizes and nonnegative integral offset and spacing";
    if (offset.x + cell.x > image.x || offset.y + cell.y > image.y) return NULL;
    size_t columns = (size_t)floor((image.x - offset.x - cell.x) / (cell.x + spacing.x)) + 1;
    size_t rows = (size_t)floor((image.y - offset.y - cell.y) / (cell.y + spacing.y)) + 1;
    if (columns > ANIMATION_FRAME_LIMIT / rows) return "animation grid exceeds 4096 complete cells";
    *count = columns * rows;
    if (regions) {
        for (size_t row = 0; row < rows; ++row) {
            for (size_t column = 0; column < columns; ++column) {
                regions[row * columns + column] = (Rect){offset.x + column * (cell.x + spacing.x),
                    offset.y + row * (cell.y + spacing.y), cell.x, cell.y};
            }
        }
    }
    return NULL;
}

const char *animation_select(Animator *player, Text name, const GameClock *clock)
{
    size_t index = name.length ? find_clip(player->definition, name) : initial_clip(player->definition);
    if (index >= player->definition->count) return "animation clip does not exist";
    select_index(player, index, ANIMATION_STOPPED, clock);
    return NULL;
}

void animation_observe_definition(Animator *player, void (*changed)(void *), void *context)
{
    player->definition_changed = changed;
    player->definition_context = context;
}

const char *animation_replace_definition(Animator *player, AnimationDef *definition, const GameClock *clock)
{
    if (player->definition == definition) return NULL;
    size_t index = find_clip(definition, animation_current_clip(player));
    if (index >= definition->count) index = initial_clip(definition);
    unlink_definition(player);
    player->definition = definition;
    link_definition(player);
    select_index(player, index, ANIMATION_STOPPED, clock);
    if (player->definition_changed) player->definition_changed(player->definition_context);
    return NULL;
}

const char *animation_instance(AnimationSystem *system, AnimationDef *definition, bool automatic, bool unscaled, Animator **result)
{
    Animator *player = calloc(1, sizeof *player);
    if (!player) {
        return "out of memory creating animation instance";
    }
    *player = (Animator){
        .system = system, .definition = definition, .clip = definition->editable ? initial_clip(definition) : definition->count ? 0 : SIZE_MAX, .speed = 1,
        .state = ANIMATION_STOPPED, .automatic = automatic, .unscaled = unscaled,
    };
    link_definition(player);
    *result = player;
    return NULL;
}

const char *animation_clone_player(const Animator *source, Animator **result)
{
    Animator *clone = malloc(sizeof *clone);
    if (!clone) {
        return "out of memory copying animation instance";
    }
    *clone = *source;
    clone->signals[ANIMATION_EVENT] = (ObjectHandle){0};
    clone->signals[ANIMATION_FINISHED] = (ObjectHandle){0};
    clone->scheduled = false;
    clone->definition_changed = NULL;
    clone->definition_context = NULL;
    clone->previous = clone->next = NULL;
    link_definition(clone);
    if (clone->state == ANIMATION_PLAYING) link_active(clone);
    *result = clone;
    return NULL;
}

void animation_destroy_player(Animator *player)
{
    if (player) {
        unlink_active(player);
        unlink_definition(player);
        free(player);
    }
}

static size_t frame_index(const AnimationClip *clip, AnimationDirection direction, size_t phase)
{
    if (direction == ANIMATION_REVERSE) {
        return clip->count - 1 - phase;
    }
    return phase < clip->count ? phase : clip->count * 2 - 2 - phase;
}

static size_t phase_count(const AnimationClip *clip, const Animator *player)
{
    if (player->direction == ANIMATION_PING_PONG && clip->count > 1) {
        return clip->count * 2 - (player->loop ? 2 : 1);
    }
    return clip->count;
}

static uint64_t phase_start(const AnimationClip *clip, AnimationDirection direction, size_t phase)
{
    if (direction == ANIMATION_REVERSE) {
        return clip->forward_duration - clip->frames[clip->count - 1 - phase].end;
    }
    if (phase >= clip->count) {
        size_t frame = frame_index(clip, direction, phase);
        return clip->forward_duration + (clip->frames[clip->count - 2].end - clip->frames[frame].end);
    }
    return phase ? clip->frames[phase - 1].end : 0;
}

static uint64_t phase_end(const AnimationClip *clip, AnimationDirection direction, size_t phase)
{
    size_t frame = frame_index(clip, direction, phase);
    return phase_start(clip, direction, phase) + clip->frames[frame].duration;
}

static const char *queue_notice(AnimationSystem *system, ObjectHandle signal, Value tag, size_t frame)
{
    if (!signal.generation) {
        return NULL;
    }
    if (system->notice_count == ANIMATION_NOTICE_LIMIT || !reserve(&system->notices, &system->notice_capacity,
        system->notice_count + 1, sizeof *system->notices)) {
        return "animation event capacity exceeded";
    }
    value_retain(tag);
    system->notices[system->notice_count++] = (AnimationNotice){signal, tag, (int64_t)frame};
    return NULL;
}

static const char *queue_frame(Animator *player, const AnimationClip *clip, AnimationDirection direction, size_t phase)
{
    size_t index = frame_index(clip, direction, phase);
    Value tag = clip->frames[index].event;
    if (tag.kind != VALUE_VOID && value_string_text(tag).length) {
        return queue_notice(player->system, player->signals[ANIMATION_EVENT], tag, index);
    }
    return NULL;
}

const char *animation_play(Animator *player, Text name, AnimationDirection direction, int loop, bool restart, const GameClock *clock)
{
    size_t index = find_clip(player->definition, name);
    if (index == player->definition->count) {
        return "animation clip does not exist";
    }
    const AnimationClip *clip = player->definition->clips + index;
    if (!clip->count) return animation_select(player, name, clock);
    bool repeat = loop < 0 ? clip->loop : loop != 0;
    if (restart || player->state == ANIMATION_STOPPED || player->clip != index || player->direction != direction ||
        player->loop != repeat) {
        const char *failure = queue_frame(player, clip, direction, 0);
        if (failure) {
            return failure;
        }
        player->clip = index;
        player->phase = 0;
        player->position = 0;
        player->direction = direction;
        player->loop = repeat;
    }
    player->synced = game_clock_elapsed(clock, !player->unscaled);
    set_state(player, ANIMATION_PLAYING);
    return NULL;
}

static void discard_notices(AnimationSystem *system, size_t start)
{
    for (size_t i = start; i < system->notice_count; ++i) {
        value_release(system->notices[i].tag);
    }
    system->notice_count = start;
}

static const char *advance(Animator *player, long double elapsed)
{
    if (player->state != ANIMATION_PLAYING || elapsed <= 0) {
        return NULL;
    }
    const AnimationClip *clip = selected_clip(player);
    long double amount = elapsed * player->speed;
    if (!isfinite(amount)) {
        return "animation update interval exceeds the clock range";
    }
    size_t phases = phase_count(clip, player);
    if (player->loop && (!clip->tagged || !player->signals[ANIMATION_EVENT].generation)) {
        amount = fmodl(amount, (long double)phase_end(clip, player->direction, phases - 1));
    }
    size_t phase = player->phase;
    size_t begin = player->system->notice_count;
    size_t transitions = 0;
    long double position = player->position;
    for (;;) {
        size_t frame = frame_index(clip, player->direction, phase);
        long double duration = (long double)clip->frames[frame].duration;
        long double remaining = duration - position;
        if (amount < remaining) {
            player->phase = phase;
            player->position = position + amount;
            return NULL;
        }
        if (++transitions > ANIMATION_TRANSITION_LIMIT) {
            discard_notices(player->system, begin);
            return "animation update crossed too many frame boundaries";
        }
        if (phase + 1 == phases && !player->loop) {
            const char *failure = queue_notice(player->system, player->signals[ANIMATION_FINISHED], (Value){0}, frame);
            if (failure) {
                discard_notices(player->system, begin);
                return failure;
            }
            player->phase = phase;
            player->position = duration;
            set_state(player, ANIMATION_STOPPED);
            return NULL;
        }
        amount -= remaining;
        phase = phase + 1 == phases ? 0 : phase + 1;
        position = 0;
        const char *failure = queue_frame(player, clip, player->direction, phase);
        if (failure) {
            discard_notices(player->system, begin);
            return failure;
        }
    }
}

const char *animation_sync(Animator *player, const GameClock *clock)
{
    if (!player->automatic) {
        return NULL;
    }
    long double now = game_clock_elapsed(clock, !player->unscaled);
    const char *failure = advance(player, now - player->synced);
    if (!failure) {
        player->synced = now;
    }
    return failure;
}

const char *animation_pause(Animator *player, bool pause, const GameClock *clock)
{
    const char *failure = animation_sync(player, clock);
    if (!failure && player->state != ANIMATION_STOPPED) {
        set_state(player, pause ? ANIMATION_PAUSED : ANIMATION_PLAYING);
    }
    return failure;
}

void animation_stop(Animator *player)
{
    player->phase = 0;
    player->position = 0;
    set_state(player, ANIMATION_STOPPED);
}

const char *animation_speed(Animator *player, double speed, const GameClock *clock)
{
    if (!(speed >= 0.01 && speed <= 32)) {
        return "animation speed must be in 0.01..32";
    }
    const char *failure = animation_sync(player, clock);
    if (!failure) {
        player->speed = speed;
    }
    return failure;
}

const char *animation_set_frame(Animator *player, int64_t frame)
{
    const AnimationClip *clip = selected_clip(player);
    if (!clip || frame < 0 || (uint64_t)frame >= clip->count) {
        return "frame is outside the selected clip";
    }
    player->phase = player->direction == ANIMATION_REVERSE ? clip->count - 1 - (size_t)frame : (size_t)frame;
    player->position = 0;
    return NULL;
}

const char *animation_set_progress(Animator *player, double progress)
{
    if (!(progress >= 0 && progress <= 1)) {
        return "animation progress must be in 0..1";
    }
    const AnimationClip *clip = selected_clip(player);
    if (!clip) return "animation instance has no selected clip";
    if (!clip->count) return "animation clip has no frames";
    size_t first = 0, last = phase_count(clip, player) - 1;
    long double target = (long double)progress * (long double)phase_end(clip, player->direction, last);
    while (first < last) {
        size_t middle = first + (last - first) / 2;
        if (target < (long double)phase_end(clip, player->direction, middle)) {
            last = middle;
        } else {
            first = middle + 1;
        }
    }
    size_t frame = frame_index(clip, player->direction, first);
    player->phase = first;
    player->position = fmaxl(0, fminl((long double)clip->frames[frame].duration,
                                    target - (long double)phase_start(clip, player->direction, first)));
    return NULL;
}

bool animation_progress(const Animator *player, double *result)
{
    const AnimationClip *clip = selected_clip(player);
    if (!clip || !clip->count) {
        return false;
    }
    size_t last = phase_count(clip, player) - 1;
    long double elapsed = (long double)phase_start(clip, player->direction, player->phase) + player->position;
    *result = (double)(elapsed / (long double)phase_end(clip, player->direction, last));
    return true;
}

const char *animation_update(Animator *player, double seconds)
{
    if (player->automatic) {
        return "manual animation updates require automatic = false";
    }
    uint64_t nanos;
    return game_clock_duration(seconds, &nanos) ? advance(player, (long double)nanos) : "invalid animation update duration";
}

const char *animation_tick(AnimationSystem *system, const GameClock *clock)
{
    for (Animator *player = system->players; player;) {
        Animator *next = player->next;
        const char *failure = animation_sync(player, clock);
        if (failure) return failure;
        player = next;
    }
    return NULL;
}

bool animation_deadlines(const AnimationSystem *system, const GameClock *clock, uint64_t *deadline, bool *scaled)
{
    bool scheduled = false;
    for (const Animator *player = system->players; player; player = player->next) {
        if (!player->automatic || player->state != ANIMATION_PLAYING) {
            continue;
        }
        const AnimationClip *clip = selected_clip(player);
        bool events = clip->tagged && player->signals[ANIMATION_EVENT].generation;
        bool finishes = !player->loop && player->signals[ANIMATION_FINISHED].generation;
        if (!events && !finishes) {
            continue;
        }
        bool scaled_clock = !player->unscaled;
        *scaled |= scaled_clock;
        size_t frame = frame_index(clip, player->direction, player->phase);
        long double remaining = (long double)clip->frames[frame].duration - player->position;
        if (scaled_clock && clock->scale == 0) {
            continue;
        }
        uint64_t when;
        if (game_clock_deadline(clock, scaled_clock, player->synced + remaining / player->speed, &when)) {
            if (when == clock->now && game_clock_elapsed(clock, scaled_clock) <= player->synced) {
                if (when == UINT64_MAX) {
                    continue;
                }
                ++when;
            }
            scheduled = true;
            if (when < *deadline) {
                *deadline = when;
            }
        }
    }
    return scheduled;
}

AnimationState animation_state(const Animator *player)
{
    return player->state;
}

double animation_playback_speed(const Animator *player)
{
    return player->speed;
}

AnimationDef *animation_definition(const Animator *player)
{
    return player->definition;
}

Text animation_current_clip(const Animator *player)
{
    return animation_clip_name(player->definition, player->clip);
}

Image *animation_image(const Animator *player)
{
    const AnimationClip *clip = selected_clip(player);
    return clip && clip->count ? clip->frames[frame_index(clip, player->direction, player->phase)].image : NULL;
}

bool animation_frame(const Animator *player, bool cell, int64_t *result)
{
    const AnimationClip *clip = selected_clip(player);
    if (!clip || !clip->count) {
        return false;
    }
    size_t index = frame_index(clip, player->direction, player->phase);
    *result = cell ? clip->frames[index].cell : (int64_t)index;
    return true;
}

void animation_set_signal(Animator *player, AnimationSignal kind, ObjectHandle handle)
{
    player->signals[kind] = handle;
}

ObjectHandle animation_signal(const Animator *player, AnimationSignal kind)
{
    return player ? player->signals[kind] : (ObjectHandle){0};
}

void animation_clear_notices(AnimationSystem *system)
{
    discard_notices(system, 0);
}

void animation_system_destroy(AnimationSystem *system)
{
    animation_clear_notices(system);
    free(system->notices);
    *system = (AnimationSystem){0};
}
