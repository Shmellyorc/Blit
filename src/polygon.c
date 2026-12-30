#include "polygon.h"

#include <float.h>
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

static bool intersects(Vec2 a, Vec2 b, Vec2 c, Vec2 d, double ac, double ad)
{
    double ca = cross(c, d, a), cb = cross(c, d, b);
    if (ac != 0 && ad != 0 && ca != 0 && cb != 0) {
        return (ac < 0) != (ad < 0) && (ca < 0) != (cb < 0);
    }
    return (ac == 0 && point_in_box(c, a, b)) || (ad == 0 && point_in_box(d, a, b)) ||
           (ca == 0 && point_in_box(a, c, d)) || (cb == 0 && point_in_box(b, c, d));
}

// Add one term to a nonoverlapping sum, retaining the rounding remainder
// at each step. Six products contribute at most twelve nonzero terms.
static size_t add_term(double terms[12], size_t count, double value)
{
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        double term = terms[i];
        double sum = value + term;
        double part = sum - value;
        double error = (value - (sum - part)) + (term - part);
        if (error != 0) terms[used++] = error;
        value = sum;
    }
    if (value != 0) terms[used++] = value;
    return used;
}

static int segment_side(Vec2 a, Vec2 b, Vec2 p)
{
    if ((a.x == p.x && a.y == p.y) || (b.x == p.x && b.y == p.y)) return 0;
    double left = (b.x - a.x) * (p.y - a.y), right = (b.y - a.y) * (p.x - a.x);
    double det = left - right;
    // The two differences and product on each side can round. Use the
    // fast sign only when the determinant exceeds the rounding bound.
    if (fabs(det) > 4 * DBL_EPSILON * (fabs(left) + fabs(right))) return det > 0 ? 1 : -1;

    // Re-evaluate from the original coordinates so a narrow gap does
    // not turn into contact when a difference or product rounds.
    double x[] = {a.x, b.x, p.x, -a.y, -b.y, -p.y};
    double y[] = {b.y, p.y, a.y, b.x, p.x, a.x};
    double terms[12];
    size_t count = 0;
    for (size_t i = 0; i < 6; ++i) {
        double product = x[i] * y[i];
        count = add_term(terms, count, fma(x[i], y[i], -product));
        count = add_term(terms, count, product);
    }
    return !count ? 0 : terms[count - 1] > 0 ? 1 : -1;
}

bool polygon_box_outside_line(Vec2 start, Vec2 finish, Vec2 low, Vec2 high)
{
    // The signed area is smallest and largest at opposite corners.
    // Keep the box if the line touches either extreme.
    bool right = finish.x > start.x, down = finish.y > start.y;
    Vec2 least = {down ? high.x : low.x, right ? low.y : high.y};
    Vec2 most = {down ? low.x : high.x, right ? high.y : low.y};
    return segment_side(start, finish, least) > 0 || segment_side(start, finish, most) < 0;
}

bool polygon_intersects_segment(const Vec2 *points, size_t count, Vec2 start, Vec2 finish)
{
    // Crossing or touching an edge blocks the segment. If there is no
    // crossing, one endpoint determines whether the whole segment is inside.
    bool inside = false;
    for (size_t i = 0, previous = count - 1; i < count; previous = i++) {
        Vec2 a = points[previous], b = points[i];
        int first = segment_side(a, b, start), last = segment_side(a, b, finish);
        if ((!first && point_in_box(start, a, b)) || (!last && point_in_box(finish, a, b))) return true;
        if (!first && !last && (point_in_box(a, start, finish) || point_in_box(b, start, finish))) return true;
        if (first * last < 0) {
            int u = segment_side(start, finish, a), v = segment_side(start, finish, b);
            if (u * v <= 0) return true;
        }
        if ((a.y > start.y) != (b.y > start.y) && (first > 0) == (b.y > a.y)) inside = !inside;
    }
    return inside;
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
        Vec2 a = points[i], b = points[i + 1 == length ? 0 : i + 1];
        if (!(fabs(a.x) <= coordinate_limit && fabs(a.y) <= coordinate_limit) || (a.x == b.x && a.y == b.y)) {
            return POLYGON_INVALID_POINTS;
        }
        // Each candidate edge starts where the previous one ended.
        // Keep the signed area for that shared endpoint. Skip adjacent edges.
        size_t end = i == 0 ? length - 1 : length;
        if (i + 2 >= end) continue;
        double ac = cross(a, b, points[i + 2]);
        double min_x = a.x < b.x ? a.x : b.x, max_x = a.x < b.x ? b.x : a.x;
        for (size_t j = i + 2; j < end; ++j) {
            Vec2 c = points[j], d = points[j + 1 == length ? 0 : j + 1];
            double ad = cross(a, b, d);
            // Opposite signs can indicate a crossing. Overlapping x ranges
            // still need the original endpoint and collinearity checks.
            bool separate = (c.x < min_x && d.x < min_x) || (c.x > max_x && d.x > max_x);
            if ((!separate || (ac < 0) != (ad < 0)) && intersects(a, b, c, d, ac, ad)) {
                return POLYGON_NONSIMPLE;
            }
            ac = ad;
        }
    }
    contour->count = 0;
    double twice_area = 0;
    for (size_t i = 0; i < length; ++i) {
        Vec2 previous = points[i == 0 ? length - 1 : i - 1];
        Vec2 point = points[i], next = points[i + 1 == length ? 0 : i + 1];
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
