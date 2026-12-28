#ifndef BLIT_LIGHT_VISIBILITY_H
#define BLIT_LIGHT_VISIBILITY_H

#include "value.h"

// In one quarter of the light, a ray has direction (1, slope).
// Store inverse depth at each end of a visible segment.
typedef struct {
    double lo, hi, left, right;
} LightSpan;

typedef struct {
    LightSpan *data;
    size_t count, capacity;
} LightSide;

typedef struct {
    Rect box;
    size_t first, count;
} LightBlocker;

typedef struct {
    LightBlocker *data;
    size_t count, capacity;
    Vec2 *points;
    size_t used, allocated;
    double reach;
} LightBlockers;

typedef struct {
    LightBlockers blockers;
    Vec2 center;
    double radius;
    bool blocked, clipped;
    LightSide sides[4], scratch;
} LightVisibility;

void visibility_destroy(LightVisibility *view);
const char *visibility_begin(LightVisibility *view, Vec2 center, double radius);
void visibility_collect(LightVisibility *view, double shadow_radius);
const char *visibility_sample(LightVisibility *view, Vec2 center, double radius);
const char *visibility_rect(LightVisibility *view, Rect box);
const char *visibility_wall(LightVisibility *view, const Vec2 *points, size_t count);

#endif
