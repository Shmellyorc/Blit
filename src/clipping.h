#ifndef BLIT_CLIPPING_H
#define BLIT_CLIPPING_H

#include "image.h"
#include "value.h"

typedef enum {
    CLIP_RECTANGLE, CLIP_CIRCLE, CLIP_POLYGON, CLIP_IMAGE,
} ClipKind;

typedef enum {
    MASK_ALPHA, MASK_INVERSE, MASK_STENCIL, MASK_COLOR, MASK_MODE_COUNT,
} MaskMode;

typedef struct {
    ClipKind kind;
    Rect bounds;
    Vec2 center;
    double radius;
    const Vec2 *vertices;
    size_t count;
    ImageView image;
    Vec2 scale;
    double rotation;
    double feather;
    double opacity;
    uint32_t key;
    MaskMode mode;
    bool subtract;
    bool linear;
} ClipSpec;

// A null mask on success means the bounds alone clip the prior mask.
const char *clip_rasterize(const ClipSpec *spec, int width, int height, Vec2 origin, Vec2 scale,
                           const uint8_t *prior, bool even_scissor, uint8_t **rgba, Rect *coverage_bounds);

#endif
