#include "particles_shape.h"

#include <math.h>
#include <stdlib.h>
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

static bool near_point(Vec2 point)
{
    return fabs(point.x) <= 1e6 && fabs(point.y) <= 1e6;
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

static const char *triangulate(const Vec2 *polygon, size_t length, EmissionShape *result)
{
    if (length < 3 || length > PARTICLE_POLYGON_LIMIT) {
        return "particle emission polygon needs 3..128 points";
    }
    for (size_t i = 0; i < length; ++i) {
        Vec2 a = polygon[i], b = polygon[(i + 1) % length];
        if (!near_point(a) || (a.x == b.x && a.y == b.y)) {
            return "particle emission polygon has invalid or coincident points";
        }
        for (size_t j = i + 2; j < length && !(i == 0 && j + 1 == length); ++j) {
            if (intersects(a, b, polygon[j], polygon[(j + 1) % length])) {
                return "particle emission polygon must be simple";
            }
        }
    }
    unsigned indices[PARTICLE_POLYGON_LIMIT];
    size_t count = 0;
    double twice_area = 0;
    for (size_t i = 0; i < length; ++i) {
        Vec2 previous = polygon[(i + length - 1) % length], point = polygon[i], next = polygon[(i + 1) % length];
        twice_area += point.x * next.y - point.y * next.x;
        if (cross(previous, point, next) != 0) {
            indices[count++] = (unsigned)i;
        } else if (!point_in_box(point, previous, next)) {
            return "particle emission polygon has a folded edge";
        }
    }
    if (twice_area == 0 || count < 3) {
        return "particle emission polygon needs a nonzero area";
    }
    ParticleTriangle *triangles = malloc((count - 2) * sizeof *triangles);
    if (!triangles) {
        return "out of memory triangulating particle emission polygon";
    }
    size_t triangle_count = 0;
    double cumulative = 0, sign = twice_area > 0 ? 1 : -1;
    while (count >= 3) {
        size_t index = 0;
        while (index < count && !is_ear(polygon, indices, count, index, sign)) {
            ++index;
        }
        if (index == count) {
            free(triangles);
            return "particle emission polygon could not be triangulated";
        }
        Vec2 a = polygon[indices[(index + count - 1) % count]], b = polygon[indices[index]];
        Vec2 c = polygon[indices[(index + 1) % count]];
        cumulative += fabs(cross(a, b, c));
        triangles[triangle_count++] = (ParticleTriangle){{a, b, c}, cumulative};
        --count;
        memmove(indices + index, indices + index + 1, (count - index) * sizeof *indices);
    }
    result->triangles = triangles;
    result->count = triangle_count;
    return NULL;
}

bool particles_shape(Text name, ParticleShape *result)
{
    if (text_equal(name, text_from_cstr("point"))) {
        *result = PARTICLE_POINT;
    } else if (text_equal(name, text_from_cstr("rect"))) {
        *result = PARTICLE_RECT;
    } else if (text_equal(name, text_from_cstr("circle"))) {
        *result = PARTICLE_CIRCLE;
    } else if (text_equal(name, text_from_cstr("polygon"))) {
        *result = PARTICLE_POLYGON;
    } else {
        return false;
    }
    return true;
}

const char *particle_shape_create(ParticleShape shape, Rect rectangle, double radius, const Vec2 *polygon,
                                   size_t count, EmissionShape *result)
{
    *result = (EmissionShape){.kind = shape};
    switch (shape) {
    case PARTICLE_POINT: return NULL;
    case PARTICLE_RECT:
        if (!near_point((Vec2){rectangle.x, rectangle.y}) ||
            !near_point((Vec2){rectangle.x + rectangle.width, rectangle.y + rectangle.height}) ||
            !(rectangle.width > 0 && rectangle.height > 0)) {
            return "particle emission rectangle needs positive dimensions inside the supported range";
        }
        result->rectangle = rectangle;
        return NULL;
    case PARTICLE_CIRCLE:
        if (!(radius > 0 && radius <= 1e6)) {
            return "particle emission circle needs a positive radius up to 1000000 pixels";
        }
        result->radius = radius;
        return NULL;
    case PARTICLE_POLYGON: return triangulate(polygon, count, result);
    }
    return "unknown particle emission shape";
}

Vec2 particle_shape_sample(const EmissionShape *shape, RandomState *random)
{
    switch (shape->kind) {
    case PARTICLE_RECT: {
        double x = random_fraction(random), y = random_fraction(random);
        return (Vec2){shape->rectangle.x + x * shape->rectangle.width, shape->rectangle.y + y * shape->rectangle.height};
    }
    case PARTICLE_CIRCLE: {
        double angle = random_fraction(random) * 6.2831853071795864769;
        double radius = sqrt(random_fraction(random)) * shape->radius;
        return (Vec2){cos(angle) * radius, sin(angle) * radius};
    }
    case PARTICLE_POLYGON: {
        size_t first = 0, last = shape->count - 1;
        double area = random_fraction(random) * shape->triangles[last].end;
        while (first < last) {
            size_t middle = first + (last - first) / 2;
            if (area < shape->triangles[middle].end) {
                last = middle;
            } else {
                first = middle + 1;
            }
        }
        const Vec2 *points = shape->triangles[first].points;
        double u = sqrt(random_fraction(random)), v = random_fraction(random);
        return (Vec2){(1 - u) * points[0].x + u * ((1 - v) * points[1].x + v * points[2].x),
                      (1 - u) * points[0].y + u * ((1 - v) * points[1].y + v * points[2].y)};
    }
    default: return (Vec2){0, 0};
    }
}
