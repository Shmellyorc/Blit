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
    Vec2 center;
    double radius;
    bool blocked, clipped;
    LightSide sides[4], scratch;
} LightVisibility;

void visibility_destroy(LightVisibility *view);
const char *visibility_begin(LightVisibility *view, Vec2 center, double radius);
const char *visibility_rect(LightVisibility *view, Rect box);
const char *visibility_wall(LightVisibility *view, const Vec2 *points, size_t count);

#endif
