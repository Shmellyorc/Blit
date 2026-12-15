#include "geometry.h"

#include <math.h>

static bool position_between(double point, double low, double width)
{
    return point >= low && point - low <= width;
}

bool geometry_point_in_rect(Vec2 point, Rect rect)
{
    return position_between(point.x, rect.x, rect.width) && position_between(point.y, rect.y, rect.height);
}

static bool axes_intersect(double a, double width_a, double b, double width_b)
{
    return a <= b ? b - a <= width_a : a - b <= width_b;
}

bool geometry_rects_intersect(Rect a, Rect b)
{
    return axes_intersect(a.x, a.width, b.x, b.width) &&
           axes_intersect(a.y, a.height, b.y, b.height);
}

Rect geometry_rect_intersection(Rect first, Rect second)
{
    double x = fmax(first.x, second.x), y = fmax(first.y, second.y);
    double width = fmin(first.width - (x - first.x), second.width - (x - second.x));
    double height = fmin(first.height - (y - first.y), second.height - (y - second.y));
    return (Rect){x, y, fmax(0, width), fmax(0, height)};
}

static const char *radius_value(Value value, double *radius)
{
    Value cast;
    const char *failure = value_coerce(value, TYPE_FLOAT, &cast);
    if (failure) {
        return failure;
    }
    if (cast.as.decimal < 0.0) {
        return "circle radius must be nonnegative";
    }
    *radius = cast.as.decimal;
    return NULL;
}

static bool within_combined_radii(Vec2 a, Vec2 b, double radius_a, double radius_b)
{
    long double x = (long double)a.x - b.x;
    long double y = (long double)a.y - b.y;
    long double radius = (long double)radius_a + radius_b;
    if (!isfinite(x) || !isfinite(y) || !isfinite(radius)) {
        x = (long double)a.x / 2 - (long double)b.x / 2;
        y = (long double)a.y / 2 - (long double)b.y / 2;
        radius = (long double)radius_a / 2 + (long double)radius_b / 2;
    }
    return hypotl(x, y) <= radius;
}

static double project_axis(double value, double start, double extent)
{
    return value < start ? start : value - start > extent ? start + extent : value;
}

static int orientation(Vec2 a, Vec2 b, Vec2 c)
{
    double largest = fmax(fmax(fabs(a.x), fabs(a.y)),
                          fmax(fmax(fabs(b.x), fabs(b.y)), fmax(fabs(c.x), fabs(c.y))));
    int exponent = 0;
    frexp(largest, &exponent);
    int shift = exponent > 400 || exponent < -400 ? -exponent : 0;
    long double ux = scalbnl(b.x, shift) - scalbnl(a.x, shift);
    long double uy = scalbnl(b.y, shift) - scalbnl(a.y, shift);
    long double vx = scalbnl(c.x, shift) - scalbnl(a.x, shift);
    long double vy = scalbnl(c.y, shift) - scalbnl(a.y, shift);
    long double determinant = ux * vy - uy * vx;
    return (determinant > 0) - (determinant < 0);
}

static bool between(Vec2 point, Vec2 a, Vec2 b)
{
    return point.x >= fmin(a.x, b.x) && point.x <= fmax(a.x, b.x) &&
           point.y >= fmin(a.y, b.y) && point.y <= fmax(a.y, b.y);
}

static bool segments_intersect(Vec2 a, Vec2 b, Vec2 c, Vec2 d)
{
    int abc = orientation(a, b, c), abd = orientation(a, b, d);
    int cda = orientation(c, d, a), cdb = orientation(c, d, b);
    return (abc * abd < 0 && cda * cdb < 0) ||
           (!abc && between(c, a, b)) || (!abd && between(d, a, b)) ||
           (!cda && between(a, c, d)) || (!cdb && between(b, c, d));
}

static const char *polygon_size(Heap *heap, Value vertices, size_t *size)
{
    HeapStatus status = heap_count(heap, vertices, size);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    if (*size < 3) {
        return "polygon requires at least three vertices";
    }
    for (size_t i = 0; i < *size; ++i) {
        Value point;
        status = heap_array_get(heap, vertices, i, &point);
        if (status != HEAP_OK) {
            return heap_status_message(status);
        }
        if (point.kind != VALUE_VEC2) {
            return "polygon vertices must be vec2 values";
        }
    }
    return NULL;
}

static Vec2 vertex(Heap *heap, Value vertices, size_t index)
{
    Value value = {0};
    heap_array_get(heap, vertices, index, &value);
    return value.as.vec2;
}

static bool point_in_polygon(Heap *heap, Vec2 point, Value vertices, size_t size)
{
    Vec2 previous = vertex(heap, vertices, size - 1);
    bool inside = false;
    for (size_t i = 0; i < size; ++i) {
        Vec2 next = vertex(heap, vertices, i);
        int turn = orientation(previous, next, point);
        if (turn == 0 && between(point, previous, next)) {
            return true;
        }
        if ((previous.y > point.y) != (next.y > point.y) &&
            ((turn > 0) == (next.y > previous.y))) {
            inside = !inside;
        }
        previous = next;
    }
    return inside;
}

static bool polygons_intersect(Heap *heap, Value left, size_t left_count, Value right, size_t right_count)
{
    Vec2 a = vertex(heap, left, left_count - 1);
    for (size_t i = 0; i < left_count; ++i) {
        Vec2 b = vertex(heap, left, i);
        Vec2 c = vertex(heap, right, right_count - 1);
        for (size_t j = 0; j < right_count; ++j) {
            Vec2 d = vertex(heap, right, j);
            if (segments_intersect(a, b, c, d)) {
                return true;
            }
            c = d;
        }
        a = b;
    }
    return point_in_polygon(heap, vertex(heap, left, 0), right, right_count) ||
           point_in_polygon(heap, vertex(heap, right, 0), left, left_count);
}

const char *geometry_test(NativeId operation, Heap *heap, const Value *a, bool *result)
{
    const char *failure;
    switch (operation) {
    case NATIVE_GEOMETRY_POINT_RECT:
        *result = geometry_point_in_rect(a[0].as.vec2, a[1].as.rect);
        return NULL;
    case NATIVE_GEOMETRY_POINT_CIRCLE: {
        double radius;
        failure = radius_value(a[2], &radius);
        if (!failure) {
            *result = within_combined_radii(a[0].as.vec2, a[1].as.vec2, 0.0, radius);
        }
        return failure;
    }
    case NATIVE_GEOMETRY_POINT_SEGMENT:
        *result = orientation(a[1].as.vec2, a[2].as.vec2, a[0].as.vec2) == 0 &&
                  between(a[0].as.vec2, a[1].as.vec2, a[2].as.vec2);
        return NULL;
    case NATIVE_GEOMETRY_POINT_POLYGON: {
        size_t size;
        failure = polygon_size(heap, a[1], &size);
        if (!failure) {
            *result = point_in_polygon(heap, a[0].as.vec2, a[1], size);
        }
        return failure;
    }
    case NATIVE_GEOMETRY_RECT_RECT:
        *result = geometry_rects_intersect(a[0].as.rect, a[1].as.rect);
        return NULL;
    case NATIVE_GEOMETRY_CIRCLE_CIRCLE: {
        double first, second;
        failure = radius_value(a[1], &first);
        if (failure) {
            return failure;
        }
        failure = radius_value(a[3], &second);
        if (!failure) {
            *result = within_combined_radii(a[0].as.vec2, a[2].as.vec2, first, second);
        }
        return failure;
    }
    case NATIVE_GEOMETRY_CIRCLE_RECT: {
        double radius;
        failure = radius_value(a[1], &radius);
        if (!failure) {
            Vec2 center = a[0].as.vec2;
            Rect bounds = a[2].as.rect;
            Vec2 nearest = {project_axis(center.x, bounds.x, bounds.width),
                            project_axis(center.y, bounds.y, bounds.height)};
            *result = within_combined_radii(center, nearest, radius, 0);
        }
        return failure;
    }
    case NATIVE_GEOMETRY_SEGMENT_SEGMENT:
        *result = segments_intersect(a[0].as.vec2, a[1].as.vec2, a[2].as.vec2, a[3].as.vec2);
        return NULL;
    case NATIVE_GEOMETRY_POLYGON_POLYGON: {
        size_t left, right;
        failure = polygon_size(heap, a[0], &left);
        if (failure) {
            return failure;
        }
        failure = polygon_size(heap, a[1], &right);
        if (!failure) {
            *result = polygons_intersect(heap, a[0], left, a[1], right);
        }
        return failure;
    }
    default: return "unknown geometry operation";
    }
}
