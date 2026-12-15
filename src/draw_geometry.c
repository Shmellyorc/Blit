#include "draw_geometry.h"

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
    if (!(bounds.width >= 0 && bounds.width <= 1e9 && bounds.height >= 0 && bounds.height <= 1e9)) {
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

const char *draw_circle(Graphics *graphics, Vec2 center, double radius, bool filled, double thickness, uint32_t color)
{
    const double pi = 3.14159265358979323846;
    enum { MAX_SEGMENTS = 512 };
    if (!within_range(center) || !(radius >= 0 && radius <= 1e9)) {
        return "circle position or radius exceeds the supported range";
    }
    if (!filled && !valid_thickness(thickness)) {
        return "circle thickness must be positive and within the supported range";
    }
    if (radius == 0) {
        return graphics_triangles(graphics, NULL, 0, color);
    }
    unsigned segments = (unsigned)fmin(MAX_SEGMENTS, fmax(12, ceil(pi * sqrt(2 * radius))));
    double angle = pi * 2 / segments;
    double cosine = cos(angle);
    double sine = sin(angle);
    double inset = filled ? 0.0 : fmax(0.0, radius - thickness);
    Vec2 vertices[MAX_SEGMENTS * 6];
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
