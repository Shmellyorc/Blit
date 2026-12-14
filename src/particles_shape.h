#ifndef BLIT_PARTICLES_SHAPE_H
#define BLIT_PARTICLES_SHAPE_H

#include "particles.h"

typedef struct {
    Vec2 points[3];
    double end;
} ParticleTriangle;

typedef struct {
    ParticleTriangle *triangles;
    size_t count;
    Rect rectangle;
    double radius;
    ParticleShape kind;
} EmissionShape;

const char *particle_shape_create(ParticleShape shape, Rect rectangle, double radius, const Vec2 *polygon,
                                   size_t count, EmissionShape *result);
Vec2 particle_shape_sample(const EmissionShape *shape, RandomState *random);

#endif
