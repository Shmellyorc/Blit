#ifndef BLIT_CLIPPING_H
#define BLIT_CLIPPING_H

#include "image.h"
#include "value.h"

typedef enum {
    CLIP_RECTANGLE, CLIP_CIRCLE, CLIP_POLYGON, CLIP_IMAGE,
} ClipKind;

typedef enum {
    MASK_ALPHA, MASK_INVERSE, MASK_STENCIL, MASK_COLOR,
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

bool mask_mode(Text text, MaskMode *mode);
const char *clip_rasterize(const ClipSpec *spec, int width, int height, const uint8_t *prior, uint8_t **rgba);

#endif
