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

typedef struct {
    int x, y, width, height;
    // Only alpha is sampled. Covered pixels store white RGB and padding is transparent.
    uint8_t *pixels;
} ClipMask;

typedef enum {
    CLIP_TIGHT, CLIP_EVEN_EDGES, CLIP_WEBGPU_ROWS,
} ClipAlignment;

// Parent bounds are the intersected clip stack in target pixels. A null
// pixel buffer on success means the scissor alone clips the prior mask.
const char *clip_rasterize(const ClipSpec *spec, int width, int height, Vec2 origin, Vec2 scale,
                           Rect parent, const ClipMask *prior, ClipAlignment alignment,
                           ClipMask *mask, Rect *coverage_bounds);

#endif
