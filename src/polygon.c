#include "polygon.h"

#include <math.h>
#include <string.h>

static double cross(Vec2 a, Vec2 b, Vec2 c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

static bool point_in_box(Vec2 point, Vec2 a, Vec2 b)
{
    return point.x >= fmin(a.x, b.x) && point.x <= fmax(a.x, b.x) &&
           point.y >= fmin(a.y, b.y) && point.y <= fmax(a.y, b.y);
}

static bool intersects(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
{
    double ac = cross(a, b, c), ad = cross(a, b, d);
    double ca = cross(c, d, a), cb = cross(c, d, b);
    if (ac != 0 && ad != 0 && ca != 0 && cb != 0) {
        return (ac < 0) != (ad < 0) && (ca < 0) != (cb < 0);
    }
    return (ac == 0 && point_in_box(c, a, b)) || (ad == 0 && point_in_box(d, a, b)) ||
           (ca == 0 && point_in_box(a, c, d)) || (cb == 0 && point_in_box(b, c, d));
}

static bool is_ear(const Vec2 *polygon, const unsigned *indices, size_t count, size_t index, double sign)
{
    unsigned a = indices[(index + count - 1) % count], b = indices[index], c = indices[(index + 1) % count];
    if (cross(polygon[a], polygon[b], polygon[c]) * sign <= 0) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        unsigned candidate = indices[i];
        if (candidate == a || candidate == b || candidate == c) {
            continue;
        }
        Vec2 point = polygon[candidate];
        if (cross(polygon[a], polygon[b], point) * sign >= 0 && cross(polygon[b], polygon[c], point) * sign >= 0 &&
            cross(polygon[c], polygon[a], point) * sign >= 0) {
            return false;
        }
    }
    return true;
}

PolygonStatus polygon_contour(const Vec2 *points, size_t length, double coordinate_limit, PolygonContour *contour)
{
    if (length < 3 || length > POLYGON_POINT_LIMIT) {
        return POLYGON_INVALID_POINTS;
    }
    for (size_t i = 0; i < length; ++i) {
        Vec2 a = points[i], b = points[(i + 1) % length];
        if (!(fabs(a.x) <= coordinate_limit && fabs(a.y) <= coordinate_limit) || (a.x == b.x && a.y == b.y)) {
            return POLYGON_INVALID_POINTS;
        }
        for (size_t j = i + 2; j < length && !(i == 0 && j + 1 == length); ++j) {
            if (intersects(a, b, points[j], points[(j + 1) % length])) {
                return POLYGON_NONSIMPLE;
            }
        }
    }
    contour->count = 0;
    double twice_area = 0;
    for (size_t i = 0; i < length; ++i) {
        Vec2 previous = points[(i + length - 1) % length], point = points[i], next = points[(i + 1) % length];
        twice_area += cross(points[0], point, next);
        if (cross(previous, point, next) != 0) {
            contour->indices[contour->count++] = (unsigned)i;
        } else if (!point_in_box(point, previous, next)) {
            return POLYGON_FOLDED_EDGE;
        }
    }
    if (twice_area == 0 || contour->count < 3) {
        return POLYGON_NO_AREA;
    }
    contour->winding = twice_area > 0 ? 1 : -1;
    return POLYGON_OK;
}

PolygonStatus polygon_partition(const Vec2 *points, size_t length, double coordinate_limit, size_t max_vertices,
                                PolygonPart parts[POLYGON_PART_LIMIT], size_t *part_count)
{
    PolygonContour contour;
    PolygonStatus status = polygon_contour(points, length, coordinate_limit, &contour);
    if (status != POLYGON_OK) return status;
    unsigned *indices = contour.indices;
    size_t count = contour.count;
    int sign = contour.winding;
    *part_count = 0;
    if (max_vertices > 3) {
        size_t i = 0;
        while (i < count && cross(points[indices[i]], points[indices[(i + 1) % count]],
                                  points[indices[(i + 2) % count]]) * sign > 0) {
            ++i;
        }
        if (i == count) {
            for (size_t start = 1; start < count - 1;) {
                size_t edge = count - start;
                if (edge >= max_vertices) {
                    edge = max_vertices - 1;
                }
                PolygonPart *part = &parts[(*part_count)++];
                part->count = edge + 1;
                part->indices[0] = indices[0];
                memcpy(part->indices + 1, indices + start, edge * sizeof *indices);
                start += edge - 1;
            }
            return POLYGON_OK;
        }
    }
    while (count >= 3) {
        size_t index = 0;
        while (index < count && !is_ear(points, indices, count, index, sign)) {
            ++index;
        }
        if (index == count) {
            return POLYGON_NO_EAR;
        }
        parts[(*part_count)++] = (PolygonPart){{indices[(index + count - 1) % count], indices[index],
                                              indices[(index + 1) % count]}, 3};
        --count;
        memmove(indices + index, indices + index + 1, (count - index) * sizeof *indices);
    }
    return POLYGON_OK;
}
