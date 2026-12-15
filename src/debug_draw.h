#ifndef BLIT_DEBUG_DRAW_H
#define BLIT_DEBUG_DRAW_H

#include "heap.h"
#include "tilemap.h"

typedef struct {
    Vec2 position;
    Vec2 cell_size;
    TilemapProjection projection;
    uint32_t lines;
    uint32_t blocked;
    uint32_t weighted;
} NavigationOverlay;

const char *debug_draw_camera(Graphics *graphics, const Camera *camera, Vec2 size, uint32_t color);
const char *debug_draw_navigation(Graphics *graphics, const CameraTransform *camera, const PathGrid *grid,
                                  const NavigationOverlay *options);
const char *debug_draw_entities(Heap *heap, Graphics *graphics, Value entities, Vec2 offset, uint32_t color);

#endif
