#ifndef BLIT_ANIMATION_H
#define BLIT_ANIMATION_H

#include "game_clock.h"
#include "image.h"
#include "value.h"

typedef struct AnimationDef AnimationDef;
typedef struct Animator Animator;

typedef enum { ANIMATION_FORWARD, ANIMATION_REVERSE, ANIMATION_PING_PONG, ANIMATION_DIRECTION_COUNT } AnimationDirection;
typedef enum { ANIMATION_EVENT, ANIMATION_FINISHED } AnimationSignal;
typedef enum { ANIMATION_PLAYING, ANIMATION_PAUSED, ANIMATION_STOPPED } AnimationState;

enum { ANIMATION_FRAME_LIMIT = 4096, ANIMATION_CLIP_LIMIT = 128 };

typedef struct {
    union {
        int64_t cell;
        Rect region;
    };
    uint64_t duration;
    Value event;
    bool irregular;
} AnimationFrameSpec;

typedef struct {
    const Image *image;
    Rect region;
    double duration;
    Value event;
    bool has_region;
} AnimationImageSpec;

typedef struct {
    ObjectHandle signal;
    Value tag;
    int64_t frame;
} AnimationNotice;

typedef struct {
    Animator *players;
    AnimationNotice *notices;
    size_t notice_count;
    size_t notice_capacity;
} AnimationSystem;

const char *animation_create(const Image *sheet, int64_t width, int64_t height, AnimationDef **result);
const char *animation_sequence(AnimationDef **result);
bool animation_editable(const AnimationDef *definition);
const char *animation_set_clip(AnimationDef *definition, Text name, const AnimationImageSpec *frames,
                               size_t count, double fps, bool loop, const GameClock *clock);
const char *animation_rename_clip(AnimationDef *definition, Text name, Text replacement);
const char *animation_duplicate_clip(AnimationDef *definition, Text name, Text replacement);
const char *animation_delete_clip(AnimationDef *definition, Text name, const GameClock *clock);
bool animation_clip_info(const AnimationDef *definition, size_t index, size_t *count, double *fps, bool *loop);
bool animation_clip_duration(const AnimationDef *definition, Text name, double *seconds);
bool animation_clip_frame(const AnimationDef *definition, size_t clip, size_t index, AnimationImageSpec *result);
Vec2 animation_intrinsic_size(const AnimationDef *definition);
const char *animation_grid_regions(Vec2 image, Vec2 cell, Vec2 offset, Vec2 spacing, Rect *regions, size_t *count);
void animation_retain(AnimationDef *definition);
void animation_release(AnimationDef *definition);
const char *animation_add(AnimationDef *definition, Text name, const AnimationFrameSpec *frames, size_t count, bool loop);
bool animation_clip_index(const AnimationDef *definition, Text name, size_t *result);
size_t animation_clip_count(const AnimationDef *definition);
Vec2 animation_sheet_size(const AnimationDef *definition);
Text animation_clip_name(const AnimationDef *definition, size_t clip);
Image *animation_sample(const AnimationDef *definition, size_t clip, double seconds);
const char *animation_instance(AnimationSystem *system, AnimationDef *definition, bool automatic, bool unscaled, Animator **result);
const char *animation_clone_player(const Animator *source, Animator **result);
void animation_destroy_player(Animator *player);
void animation_observe_definition(Animator *player, void (*changed)(void *), void *context);
const char *animation_replace_definition(Animator *player, AnimationDef *definition, const GameClock *clock);
const char *animation_select(Animator *player, Text name, const GameClock *clock);

const char *animation_play(Animator *player, Text name, AnimationDirection direction, int loop, bool restart, const GameClock *clock);
const char *animation_pause(Animator *player, bool pause, const GameClock *clock);
void animation_stop(Animator *player);
const char *animation_speed(Animator *player, double speed, const GameClock *clock);
const char *animation_set_frame(Animator *player, int64_t frame);
const char *animation_set_progress(Animator *player, double progress);
bool animation_progress(const Animator *player, double *result);
const char *animation_update(Animator *player, double seconds);
const char *animation_sync(Animator *player, const GameClock *clock);
const char *animation_tick(AnimationSystem *system, const GameClock *clock);
bool animation_deadlines(const AnimationSystem *system, const GameClock *clock, uint64_t *deadline, bool *scaled);
AnimationState animation_state(const Animator *player);
double animation_playback_speed(const Animator *player);
AnimationDef *animation_definition(const Animator *player);
Text animation_current_clip(const Animator *player);
Image *animation_image(const Animator *player);
bool animation_frame(const Animator *player, bool cell, int64_t *result);
void animation_set_signal(Animator *player, AnimationSignal kind, ObjectHandle handle);
ObjectHandle animation_signal(const Animator *player, AnimationSignal kind);
void animation_clear_notices(AnimationSystem *system);
void animation_system_destroy(AnimationSystem *system);

#endif
