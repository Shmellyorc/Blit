#ifndef BLIT_POLYGON_H
#define BLIT_POLYGON_H

#include "value.h"

enum { POLYGON_POINT_LIMIT = 128, POLYGON_PART_LIMIT = POLYGON_POINT_LIMIT - 2, POLYGON_PART_VERTICES = 8 };

typedef enum {
    POLYGON_OK, POLYGON_INVALID_POINTS, POLYGON_NONSIMPLE, POLYGON_FOLDED_EDGE, POLYGON_NO_AREA, POLYGON_NO_EAR,
} PolygonStatus;

typedef struct {
    unsigned indices[POLYGON_PART_VERTICES];
    size_t count;
} PolygonPart;

typedef struct {
    unsigned indices[POLYGON_POINT_LIMIT];
    size_t count;
    int winding;
} PolygonContour;

bool polygon_box_outside_line(Vec2 start, Vec2 finish, Vec2 low, Vec2 high);
bool polygon_intersects_segment(const Vec2 *points, size_t count, Vec2 start, Vec2 finish);
PolygonStatus polygon_contour(const Vec2 *points, size_t length, double coordinate_limit, PolygonContour *contour);
PolygonStatus polygon_partition(const Vec2 *points, size_t length, double coordinate_limit, size_t max_vertices,
                                PolygonPart parts[POLYGON_PART_LIMIT], size_t *part_count);

#endif
