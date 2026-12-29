#include "draw_geometry.h"
#include "polygon.h"

#include <math.h>

static bool within_range(Vec2 point)
{
    return fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9;
}

static bool valid_thickness(double thickness)
{
    return thickness > 0 && thickness <= 1e9;
}

static void quad(Vec2 *vertices, Vec2 a, Vec2 b, Vec2 c, Vec2 d)
{
    vertices[0] = a;
    vertices[1] = b;
    vertices[2] = c;
    vertices[3] = a;
    vertices[4] = c;
    vertices[5] = d;
}

static Vec2 add(Vec2 a, Vec2 b)
{
    return (Vec2){a.x + b.x, a.y + b.y};
}

static Vec2 subtract(Vec2 a, Vec2 b)
{
    return (Vec2){a.x - b.x, a.y - b.y};
}

static bool valid_rect_size(Rect bounds)
{
    return bounds.width >= 0 && bounds.width <= 1e9 && bounds.height >= 0 && bounds.height <= 1e9;
}

static void rect_corners(Rect rectangle, Vec2 points[4])
{
    double right = rectangle.x + rectangle.width;
    double bottom = rectangle.y + rectangle.height;
    points[0] = (Vec2){rectangle.x, rectangle.y};
    points[1] = (Vec2){right, rectangle.y};
    points[2] = (Vec2){right, bottom};
    points[3] = (Vec2){rectangle.x, bottom};
}

static const char *ring(Graphics *graphics, const Vec2 *outer, const Vec2 *inner, size_t corners, uint32_t color)
{
    Vec2 points[24];
    for (size_t i = 0; i < corners; ++i) {
        size_t next = (i + 1) % corners;
        quad(points + i * 6, outer[i], outer[next], inner[next], inner[i]);
    }
    return graphics_triangles(graphics, points, corners * 6, color);
}

const char *draw_pixel(Graphics *graphics, Vec2 position, uint32_t color)
{
    return draw_rect(graphics, (Rect){floor(position.x), floor(position.y), 1, 1}, true, 1, color);
}

const char *draw_line(Graphics *graphics, Vec2 start, Vec2 finish, double width, uint32_t color)
{
    if (!valid_thickness(width)) {
        return "line width must be positive and within the supported range";
    }
    if (!within_range(start) || !within_range(finish)) {
        return "line position exceeds the supported range";
    }
    Vec2 difference = subtract(finish, start);
    double length = hypot(difference.x, difference.y);
    double half = width / 2;
    if (length == 0) {
        return draw_rect(graphics, (Rect){start.x - half, start.y - half, width, width}, true, 1, color);
    }
    Vec2 offset = {-difference.y / length * half, difference.x / length * half};
    Vec2 points[6];
    quad(points, subtract(start, offset), subtract(finish, offset), add(finish, offset), add(start, offset));
    return graphics_triangles(graphics, points, 6, color);
}

const char *draw_rect(Graphics *graphics, Rect bounds, bool filled, double thickness, uint32_t color)
{
    if (!valid_rect_size(bounds)) {
        return "rectangle size exceeds the supported range";
    }
    if (!filled && !valid_thickness(thickness)) {
        return "rectangle thickness must be positive and within the supported range";
    }
    Vec2 outer[4];
    rect_corners(bounds, outer);
    if (filled || thickness * 2 >= fmin(bounds.width, bounds.height)) {
        Vec2 points[6];
        quad(points, outer[0], outer[1], outer[2], outer[3]);
        return graphics_triangles(graphics, points, 6, color);
    }
    Vec2 inner[4];
    rect_corners((Rect){bounds.x + thickness, bounds.y + thickness, bounds.width - thickness * 2,
                        bounds.height - thickness * 2}, inner);
    return ring(graphics, outer, inner, 4, color);
}

const char *draw_rounded_rect(Graphics *graphics, Rect bounds, double radius, bool filled, double thickness,
                              uint32_t color)
{
    if (!(radius >= 0) || !isfinite(radius)) return "radius must be finite and nonnegative";
    if (!valid_rect_size(bounds)) return "rectangle size exceeds the supported range";
    double half_side = fmin(bounds.width, bounds.height) / 2;
    radius = fmin(radius, half_side);
    if (radius == 0) return draw_rect(graphics, bounds, filled, thickness, color);
    if (!filled && !valid_thickness(thickness)) {
        return "rectangle thickness must be positive and within the supported range";
    }

    Vec2 corners[4];
    rect_corners(bounds, corners);
    bool visible;
    const char *failure = graphics_shape_bounds(graphics, corners, color, &visible);
    if (failure || !visible) return failure;

    double scale = graphics_shape_scale(graphics);
    const double quarter_turn = 1.57079632679489661923;
    enum { MAX_ARC_SEGMENTS = 128 };
    unsigned segments = (unsigned)fmin(MAX_ARC_SEGMENTS, fmax(3, ceil(quarter_turn * sqrt(radius * scale / 2))));
    double step = quarter_turn / segments;
    double sine = sin(step), cosine = cos(step);
    filled = filled || thickness >= half_side;
    if (filled) thickness = 0;
    double inner_radius = fmax(0, radius - thickness);
    const Vec2 inward[] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    const Vec2 start[] = {{-1, 0}, {0, -1}, {1, 0}, {0, 1}};
    Vec2 center = {bounds.x + bounds.width / 2, bounds.y + bounds.height / 2};
    Vec2 previous_outer = {bounds.x, bounds.y + bounds.height - radius};
    Vec2 previous_inner = {bounds.x + thickness, bounds.y + bounds.height - fmax(thickness, radius)};
    Vec2 vertices[4 * (MAX_ARC_SEGMENTS + 1) * 6];
    size_t count = 0;
    for (size_t corner = 0; corner < 4; ++corner) {
        Vec2 outer_center = add(corners[corner], (Vec2){inward[corner].x * radius, inward[corner].y * radius});
        Vec2 inner_center = add(corners[corner], (Vec2){inward[corner].x * (thickness + inner_radius),
                                                       inward[corner].y * (thickness + inner_radius)});
        Vec2 direction = start[corner];
        for (unsigned i = 0; i <= segments; ++i) {
            if (i == segments) direction = start[(corner + 1) % 4];
            Vec2 outer = add(outer_center, (Vec2){direction.x * radius, direction.y * radius});
            if (filled) {
                vertices[count++] = previous_outer;
                vertices[count++] = outer;
                vertices[count++] = center;
            } else {
                Vec2 inner = add(inner_center,
                                 (Vec2){direction.x * inner_radius, direction.y * inner_radius});
                quad(vertices + count, previous_outer, outer, inner, previous_inner);
                count += 6;
                previous_inner = inner;
            }
            previous_outer = outer;
            direction = (Vec2){direction.x * cosine - direction.y * sine,
                               direction.x * sine + direction.y * cosine};
        }
    }
    return graphics_triangles(graphics, vertices, count, color);
}

const char *draw_outline(Graphics *graphics, const Vec2 *points, size_t count, uint32_t color)
{
    for (size_t i = 0; i < count; ++i) {
        const char *failure = draw_line(graphics, points[i], points[(i + 1) % count], 1, color);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

const char *draw_triangle(Graphics *graphics, Vec2 a, Vec2 b, Vec2 c, bool filled, double thickness, uint32_t color)
{
    Vec2 outer[] = {a, b, c};
    if (filled) {
        return graphics_triangles(graphics, outer, 3, color);
    }
    if (!valid_thickness(thickness)) {
        return "triangle thickness must be positive and within the supported range";
    }
    if (!within_range(a) || !within_range(b) || !within_range(c)) {
        return "triangle position exceeds the supported range";
    }
    Vec2 ab = subtract(b, a), ac = subtract(c, a), bc = subtract(c, b);
    double area_twice = fabs(ab.x * ac.y - ab.y * ac.x);
    if (!(area_twice > 0)) {
        return graphics_triangles(graphics, NULL, 0, color);
    }
    double opposite_a = hypot(bc.x, bc.y), opposite_b = hypot(ac.x, ac.y), opposite_c = hypot(ab.x, ab.y);
    double perimeter = opposite_a + opposite_b + opposite_c;
    double inradius = area_twice / perimeter;
    if (thickness >= inradius) {
        return graphics_triangles(graphics, outer, 3, color);
    }
    Vec2 center = {
        (a.x * opposite_a + b.x * opposite_b + c.x * opposite_c) / perimeter,
        (a.y * opposite_a + b.y * opposite_b + c.y * opposite_c) / perimeter,
    };
    double amount = thickness / inradius;
    Vec2 inner[3];
    for (size_t i = 0; i < 3; ++i) {
        Vec2 offset = subtract(center, outer[i]);
        inner[i] = add(outer[i], (Vec2){offset.x * amount, offset.y * amount});
    }
    return ring(graphics, outer, inner, 3, color);
}

static const char *polygon_error(PolygonStatus status)
{
    switch (status) {
    case POLYGON_OK: return NULL;
    case POLYGON_INVALID_POINTS: return "polygon needs 3..128 distinct points within the supported range";
    case POLYGON_NONSIMPLE: return "polygon edges intersect";
    case POLYGON_FOLDED_EDGE: return "polygon edges fold back on themselves";
    case POLYGON_NO_AREA: return "polygon has no enclosed area";
    case POLYGON_NO_EAR: return "cannot triangulate polygon";
    }
    return "invalid polygon";
}

static const char *fill_polygon(Graphics *graphics, const Vec2 *points, size_t count, uint32_t color)
{
    PolygonPart parts[POLYGON_PART_LIMIT];
    size_t triangles;
    PolygonStatus status = polygon_partition(points, count, 1e9, 3, parts, &triangles);
    if (status != POLYGON_OK) return polygon_error(status);
    Vec2 vertices[POLYGON_PART_LIMIT * 3];
    for (size_t i = 0; i < triangles; ++i) {
        for (size_t j = 0; j < 3; ++j) vertices[i * 3 + j] = points[parts[i].indices[j]];
    }
    return graphics_triangles(graphics, vertices, triangles * 3, color);
}

typedef struct {
    Vec2 incoming[2];
    Vec2 outgoing[2];
} StrokeJoin;

static Vec2 edge_normal(Vec2 edge, double *length)
{
    *length = hypot(edge.x, edge.y);
    return (Vec2){-edge.y / *length, edge.x / *length};
}

static const char *stroke_polygon(Graphics *graphics, const Vec2 *points, size_t count, double thickness, uint32_t color)
{
    PolygonContour contour;
    PolygonStatus status = polygon_contour(points, count, 1e9, &contour);
    if (status != POLYGON_OK) return polygon_error(status);
    size_t length = contour.count;
    const unsigned *indices = contour.indices;
    StrokeJoin joins[POLYGON_POINT_LIMIT];
    Vec2 vertices[POLYGON_POINT_LIMIT * 9];
    size_t used = 0;
    double half = thickness / 2;
    double previous_length;
    Vec2 previous = edge_normal(subtract(points[indices[0]], points[indices[length - 1]]), &previous_length);
    for (size_t i = 0; i < length; ++i) {
        Vec2 point = points[indices[i]];
        double next_length;
        Vec2 next = edge_normal(subtract(points[indices[(i + 1) % length]], point), &next_length);
        double dot = previous.x * next.x + previous.y * next.y;
        double turn = previous.x * next.y - previous.y * next.x;
        double divisor = 1 + dot;
        // Limit sharp miters and keep the inner join from running past a neighboring corner.
        if (divisor >= 0.125 && half * fabs(turn) <= divisor * fmin(previous_length, next_length) / 2) {
            Vec2 offset = {(previous.x + next.x) * half / divisor, (previous.y + next.y) * half / divisor};
            Vec2 left = add(point, offset), right = subtract(point, offset);
            joins[i] = (StrokeJoin){{left, right}, {left, right}};
        } else {
            size_t outer = turn > 0 ? 1 : 0;
            double side = outer ? -half : half;
            Vec2 incoming = add(point, (Vec2){previous.x * side, previous.y * side});
            Vec2 outgoing = add(point, (Vec2){next.x * side, next.y * side});
            joins[i].incoming[outer] = incoming;
            joins[i].outgoing[outer] = outgoing;
            joins[i].incoming[1 - outer] = joins[i].outgoing[1 - outer] = point;
            vertices[used++] = incoming;
            vertices[used++] = point;
            vertices[used++] = outgoing;
        }
        previous = next;
        previous_length = next_length;
    }
    for (size_t i = 0; i < length; ++i) {
        const Vec2 *start = joins[i].outgoing;
        const Vec2 *finish = joins[(i + 1) % length].incoming;
        quad(vertices + used, start[0], finish[0], finish[1], start[1]);
        used += 6;
    }
    return graphics_triangles(graphics, vertices, used, color);
}

const char *draw_polygon(Graphics *graphics, const Vec2 *points, size_t count, bool filled, double thickness,
                         uint32_t color)
{
    if (count > 1 && points[0].x == points[count - 1].x && points[0].y == points[count - 1].y) --count;
    if (filled) return fill_polygon(graphics, points, count, color);
    if (!valid_thickness(thickness)) return "polygon thickness must be positive and within the supported range";
    return stroke_polygon(graphics, points, count, thickness, color);
}

unsigned draw_circle_segments(double pixel_radius)
{
    const double pi = 3.14159265358979323846;
    return (unsigned)fmin(DRAW_MAX_CIRCLE_SEGMENTS, fmax(12, ceil(pi * sqrt(2 * pixel_radius))));
}

const char *draw_circle(Graphics *graphics, Vec2 center, double radius, bool filled, double thickness, uint32_t color)
{
    const double pi = 3.14159265358979323846;
    if (!within_range(center) || !(radius >= 0 && radius <= 1e9)) {
        return "circle position or radius exceeds the supported range";
    }
    if (!filled && !valid_thickness(thickness)) {
        return "circle thickness must be positive and within the supported range";
    }
    if (radius == 0) {
        return graphics_triangles(graphics, NULL, 0, color);
    }
    double detail_radius = radius * fmax(1.0, graphics_shape_scale(graphics));
    unsigned segments = draw_circle_segments(detail_radius);
    double angle = pi * 2 / segments;
    double cosine = cos(angle);
    double sine = sin(angle);
    double inset = filled ? 0.0 : fmax(0.0, radius - thickness);
    Vec2 vertices[DRAW_MAX_CIRCLE_SEGMENTS * 6];
    size_t count = 0;
    Vec2 radial = {1, 0};
    for (unsigned i = 0; i < segments; ++i) {
        Vec2 next = {radial.x * cosine - radial.y * sine, radial.x * sine + radial.y * cosine};
        if (i + 1 == segments) {
            next = (Vec2){1, 0};
        }
        Vec2 a = {center.x + radius * radial.x, center.y + radius * radial.y};
        Vec2 b = {center.x + radius * next.x, center.y + radius * next.y};
        if (inset > 0) {
            Vec2 c = {center.x + inset * next.x, center.y + inset * next.y};
            Vec2 d = {center.x + inset * radial.x, center.y + inset * radial.y};
            quad(vertices + count, a, b, c, d);
            count += 6;
        } else {
            vertices[count++] = a;
            vertices[count++] = b;
            vertices[count++] = center;
        }
        radial = next;
    }
    return graphics_triangles(graphics, vertices, count, color);
}
