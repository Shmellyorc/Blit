#include "graphics.h"

#include <math.h>

static Vec2 difference(Vec2 first, Vec2 second)
{
    return (Vec2){first.x - second.x, first.y - second.y};
}

static double cross(Vec2 first, Vec2 second)
{
    return first.x * second.y - first.y * second.x;
}

const char *texture_quad(const Vec2 corners[4], bool perspective, TexturePoint points[6])
{
    float weights[] = {1, 1, 1, 1};
    if (perspective) {
        Vec2 across = difference(corners[2], corners[0]);
        Vec2 down = difference(corners[3], corners[1]);
        Vec2 delta = difference(corners[1], corners[0]);
        double determinant = cross(across, down);
        if (determinant == 0) {
            return "perspective quad requires a convex quadrilateral";
        }
        double a = cross(delta, down) / determinant, b = cross(delta, across) / determinant;
        if (!(a > 1e-5 && a < 1 - 1e-5 && b > 1e-5 && b < 1 - 1e-5)) {
            return "perspective quad requires a convex quadrilateral with intersecting diagonals";
        }
        weights[0] = (float)(1 - a);
        weights[1] = (float)(1 - b);
        weights[2] = (float)a;
        weights[3] = (float)b;
    }
    static const Vec2 uv[] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    static const unsigned indices[] = {0, 1, 2, 0, 2, 3};
    for (size_t i = 0; i < sizeof indices / sizeof indices[0]; ++i) {
        unsigned corner = indices[i];
        if (!(fabs(corners[corner].x) <= 1e9 && fabs(corners[corner].y) <= 1e9)) {
            return "quad coordinate exceeds the supported range";
        }
        points[i] = (TexturePoint){corners[corner], uv[corner], weights[corner]};
    }
    return NULL;
}
