#include "particles_shape.h"
#include "polygon.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static double cross(Vec2 a, Vec2 b, Vec2 c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

static bool near_point(Vec2 point)
{
    return fabs(point.x) <= 1e6 && fabs(point.y) <= 1e6;
}

static const char *triangulate(const Vec2 *polygon, size_t length, EmissionShape *result)
{
    if (length < 3 || length > PARTICLE_POLYGON_LIMIT) {
        return "particle emission polygon needs 3..128 points";
    }
    PolygonPart parts[POLYGON_PART_LIMIT];
    size_t count;
    switch (polygon_partition(polygon, length, 1e6, 3, parts, &count)) {
    case POLYGON_OK: break;
    case POLYGON_INVALID_POINTS: return "particle emission polygon has invalid or coincident points";
    case POLYGON_NONSIMPLE: return "particle emission polygon must be simple";
    case POLYGON_FOLDED_EDGE: return "particle emission polygon has a folded edge";
    case POLYGON_NO_AREA: return "particle emission polygon needs a nonzero area";
    case POLYGON_NO_EAR: return "particle emission polygon could not be triangulated";
    }
    ParticleTriangle *triangles = malloc(count * sizeof *triangles);
    if (!triangles) {
        return "out of memory triangulating particle emission polygon";
    }
    double cumulative = 0;
    for (size_t i = 0; i < count; ++i) {
        const unsigned *index = parts[i].indices;
        Vec2 a = polygon[index[0]], b = polygon[index[1]], c = polygon[index[2]];
        cumulative += fabs(cross(a, b, c));
        triangles[i] = (ParticleTriangle){{a, b, c}, cumulative};
    }
    result->triangles = triangles;
    result->count = count;
    return NULL;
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
