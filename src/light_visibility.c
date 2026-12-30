#include "light_visibility.h"
#include "polygon.h"
#include "source.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char no_space[] = "out of memory computing light visibility";

void visibility_destroy(LightVisibility *view)
{
    for (unsigned i = 0; i < 4; ++i) free(view->sides[i].data);
    free(view->scratch.data);
    free(view->blockers.data);
    free(view->blockers.points);
}

static bool room(LightSide *side, size_t count)
{
    return count <= side->capacity || reserve(&side->data, &side->capacity, count, sizeof *side->data);
}

static const char *reset_view(LightVisibility *view, Vec2 center, double radius)
{
    view->center = center;
    view->radius = radius;
    view->blocked = radius == 0;
    view->clipped = false;
    for (unsigned i = 0; i < 4; ++i) {
        LightSide *side = &view->sides[i];
        if (!room(side, 1)) return no_space;
        side->data[0] = (LightSpan){-1, 1, 1, 1};
        side->count = 1;
    }
    return NULL;
}

const char *visibility_begin(LightVisibility *view, Vec2 center, double radius)
{
    if (!(fabs(center.x) <= 1e9 && fabs(center.y) <= 1e9)) return "center exceeds the supported drawing range";
    if (!(radius >= 0 && radius <= 1e6)) return "radius must be between 0 and 1000000";
    view->blockers.reach = 0;
    view->blockers.count = view->blockers.used = 0;
    return reset_view(view, center, radius);
}

// Validate and copy the borrowed geometry once. No VM references survive
// the call, even when a later blocker fails validation.
void visibility_collect(LightVisibility *view, double shadow_radius)
{
    view->blockers.reach = fmax(view->radius, shadow_radius);
}

static const char *collect(LightVisibility *view, Rect box, const Vec2 *points, size_t count)
{
    LightBlockers *b = &view->blockers;
    // Keep the geometry relative to the lamp. The disk samples use the same origin.
    box.x -= view->center.x;
    box.y -= view->center.y;
    if (box.x > b->reach || box.x + box.width < -b->reach ||
        box.y > b->reach || box.y + box.height < -b->reach) return NULL;
    if (!reserve(&b->data, &b->capacity, b->count + 1, sizeof *b->data)) return no_space;
    if (count) {
        if (count > SIZE_MAX - b->used ||
            !reserve(&b->points, &b->allocated, b->used + count, sizeof *b->points)) return no_space;
        for (size_t i = 0; i < count; ++i) {
            b->points[b->used + i] = (Vec2){points[i].x - view->center.x, points[i].y - view->center.y};
        }
    }
    b->data[b->count++] = (LightBlocker){box, b->used, count};
    b->used += count;
    return NULL;
}

static double depth(LightSpan line, double slope)
{
    // Reciprocal depth varies linearly in slope, even for oblique walls.
    // Interpolate from the closer endpoint to retain the far end of grazing rays.
    if (line.left == line.right || slope == line.lo) return line.left;
    if (slope == line.hi) return line.right;
    double a = slope - line.lo, b = line.hi - slope;
    return a < b ? line.left + a / (a + b) * (line.right - line.left) :
                   line.right + b / (a + b) * (line.left - line.right);
}

static void append(LightSide *out, LightSpan line, double lo, double hi)
{
    if (lo < hi) out->data[out->count++] = (LightSpan){lo, hi, depth(line, lo), depth(line, hi)};
}

// Replace only the intervals where this edge is closer. Two lines can
// exchange order at most once within their common slope interval.
static bool overlay(LightVisibility *view, LightSide *side, LightSpan edge)
{
    size_t first = 0, end = side->count;
    if (side->data[end - 1].lo <= edge.lo) first = end - 1;
    while (first < end) {
        size_t mid = first + (end - first) / 2;
        if (side->data[mid].hi <= edge.lo) first = mid + 1;
        else end = mid;
    }
    // Adjacent faces often meet exactly at an endpoint of an untouched gap.
    LightSpan gap = side->data[first];
    if (gap.left == 1 && gap.right == 1 && edge.hi <= gap.hi &&
        edge.left >= 1 && edge.right >= 1) {
        bool before = gap.lo < edge.lo, after = edge.hi < gap.hi;
        size_t extra = (size_t)before + after;
        if (!room(side, side->count + extra)) return false;
        if (extra && first + 1 < side->count) {
            memmove(side->data + first + 1 + extra, side->data + first + 1,
                    (side->count - first - 1) * sizeof *side->data);
        }
        if (before) side->data[first++].hi = edge.lo;
        side->data[first] = edge;
        if (after) side->data[first + 1] = (LightSpan){edge.hi, gap.hi, 1, 1};
        side->count += extra;
        view->clipped = true;
        return true;
    }
    LightSide *out = &view->scratch;
    out->count = 0;
    double start = edge.lo;
    bool changed = false;
    for (end = first; end < side->count && side->data[end].lo < edge.hi; ++end) {
        LightSpan old = side->data[end];
        double lo = old.lo > edge.lo ? old.lo : edge.lo;
        double hi = old.hi < edge.hi ? old.hi : edge.hi;
        double a = depth(edge, lo) - depth(old, lo), b = depth(edge, hi) - depth(old, hi);
        if (a <= 0 && b <= 0) {
            // Leave the unchanged prefix in place until this edge becomes visible.
            if (!changed) {
                first = end + 1;
            } else {
                if (!room(out, out->count + 2)) return false;
                append(out, edge, start, lo);
                out->data[out->count++] = old;
            }
            start = hi;
            continue;
        }
        if (!room(out, out->count + 3)) return false;
        changed = true;
        double left = lo, right = hi;
        if (a < 0 || b < 0) {
            double cross = fmin(hi, lo + (hi - lo) * (a / (a - b)));
            if (a < 0) left = cross;
            else right = cross;
        }
        if (old.lo < left) {
            append(out, edge, start, lo);
            append(out, old, old.lo, left);
            start = left;
        }
        if (right < old.hi) {
            append(out, edge, start, right);
            append(out, old, right, old.hi);
            start = hi;
        }
    }
    if (!changed) return true;
    if (!room(out, out->count + 1)) return false;
    append(out, edge, start, edge.hi);
    size_t count = side->count - (end - first) + out->count;
    if (!room(side, count)) return false;
    if (end < side->count && first + out->count != end) {
        memmove(side->data + first + out->count, side->data + end, (side->count - end) * sizeof *side->data);
    }
    memcpy(side->data + first, out->data, out->count * sizeof *side->data);
    side->count = count;
    view->clipped = true;
    return true;
}

static bool segment(LightVisibility *view, Vec2 a, Vec2 b)
{
    double det = a.x * b.y - a.y * b.x;
    // Bound cancellation in the local cross product. Translating the scene
    // must not widen the contact region between the endpoints.
    if (a.x * b.x + a.y * b.y <= 0) {
        double scale = fabs(a.x * b.y) + fabs(a.y * b.x);
        if (fabs(det) <= 4 * DBL_EPSILON * scale) {
            view->blocked = true;
            return true;
        }
    }
    if (det == 0) return true;
    if (det < 0) {
        Vec2 swap = a;
        a = b;
        b = swap;
        det = -det;
    }
    // Clip rays, not projected endpoints. The wedge between a and b obeys
    // a.x * slope >= a.y and b.x * slope <= b.y in each rotated frame.
    for (unsigned i = 0; i < 4; ++i) {
        if (a.y < fabs(a.x) && b.y > -fabs(b.x) && (a.x > 0 || b.x > 0)) {
            double lo = -1, hi = 1;
            // With positive determinant the rays run from a to b. Only
            // endpoints inside this sector can narrow its slope range.
            if (a.x > 0 && a.y > -a.x) lo = a.y / a.x;
            if (b.x > 0 && b.y < b.x) hi = b.y / b.x;
            if (lo < hi) {
                double r = view->radius, dx = b.x - a.x, dy = b.y - a.y;
                double left = lo > -1 ? r / a.x : r * (dy + dx) / det;
                double right = hi < 1 ? r / b.x : r * (dy - dx) / det;
                if (left > 1 || right > 1) {
                    LightSpan edge = {lo, hi, left < 1e100 ? left : 1e100, right < 1e100 ? right : 1e100};
                    if (!overlay(view, &view->sides[i], edge)) return false;
                }
                if (lo > -1 && hi < 1) break;
            }
        }
        a = (Vec2){a.y, -a.x};
        b = (Vec2){b.y, -b.x};
    }
    return true;
}

static const char *cast_rect(LightVisibility *view, Rect box)
{
    double x = box.x - view->center.x, y = box.y - view->center.y;
    // Preserve contact at a supplied, rounded far corner even if the
    // local subtraction would leave a tiny gap.
    double u = box.x + box.width == view->center.x ? 0 : x + box.width;
    double v = box.y + box.height == view->center.y ? 0 : y + box.height;
    double r = view->radius;
    if (view->blocked || x >= r || u <= -r || y >= r || v <= -r) return NULL;
    // Limit decimal roundoff to the part of each extent within reach.
    if (x <= 0 && y <= 0 && u >= -4 * DBL_EPSILON * fmin(box.width, r) &&
        v >= -4 * DBL_EPSILON * fmin(box.height, r)) {
        view->blocked = true;
        return NULL;
    }
    if (x > 0 || u < 0) {
        double face = x > 0 ? x : u;
        if (!segment(view, (Vec2){face, y}, (Vec2){face, v})) return no_space;
    }
    if (y > 0 || v < 0) {
        double face = y > 0 ? y : v;
        if (!segment(view, (Vec2){x, face}, (Vec2){u, face})) return no_space;
    }
    return NULL;
}

const char *visibility_rect(LightVisibility *view, Rect box)
{
    if (!(box.width > 0 && box.height > 0 && fabs(box.x) <= 1e9 && fabs(box.y) <= 1e9 &&
          fabs(box.x + box.width) <= 1e9 && fabs(box.y + box.height) <= 1e9)) {
        return "blockers require positive rectangles with corners in the drawing range";
    }
    if (view->blockers.reach > 0) return collect(view, box, NULL, 0);
    return cast_rect(view, box);
}

static const char *cast_wall(LightVisibility *view, const Vec2 *points, size_t count)
{
    bool inside = false;
    Vec2 p = view->center;
    Vec2 a = {points[0].x - p.x, points[0].y - p.y};
    for (size_t i = 1; i <= count && !view->blocked; ++i) {
        Vec2 b = points[i == count ? 0 : i];
        b.x -= p.x; b.y -= p.y;
        if ((a.y > 0) != (b.y > 0) && ((a.x * b.y > a.y * b.x) == (b.y > a.y))) inside = !inside;
        if (!segment(view, a, b)) return no_space;
        if (count == 2) return NULL;
        a = b;
    }
    if (inside) view->blocked = true;
    return NULL;
}

const char *visibility_wall(LightVisibility *view, const Vec2 *points, size_t count)
{
    if (count == 2) {
        Vec2 a = points[0], b = points[1];
        if (!(fabs(a.x) <= 1e9 && fabs(a.y) <= 1e9 && fabs(b.x) <= 1e9 && fabs(b.y) <= 1e9) ||
            (a.x == b.x && a.y == b.y)) return "blocker walls require two distinct points in the drawing range";
    } else {
        PolygonContour contour;
        if (polygon_contour(points, count, 1e9, &contour) != POLYGON_OK)
            return "blocker polygons require 3..128 points forming a simple polygon";
    }
    if (view->blockers.reach > 0) {
        Vec2 lo = points[0], hi = points[0];
        for (size_t i = 1; i < count; ++i) {
            lo.x = fmin(lo.x, points[i].x);
            lo.y = fmin(lo.y, points[i].y);
            hi.x = fmax(hi.x, points[i].x);
            hi.y = fmax(hi.y, points[i].y);
        }
        return collect(view, (Rect){lo.x, lo.y, hi.x - lo.x, hi.y - lo.y}, points, count);
    }
    return cast_wall(view, points, count);
}

const char *visibility_sample(LightVisibility *view, Vec2 offset, double radius)
{
    const char *failure = reset_view(view, offset, radius);
    const LightBlockers *b = &view->blockers;
    for (size_t i = 0; i < b->count && !failure && !view->blocked; ++i) {
        const LightBlocker *shape = &b->data[i];
        failure = shape->count ? cast_wall(view, b->points + shape->first, shape->count) :
                                 cast_rect(view, shape->box);
    }
    return failure;
}
