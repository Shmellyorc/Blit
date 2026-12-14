#ifndef BLIT_PARTICLES_MOTION_H
#define BLIT_PARTICLES_MOTION_H

#include "particles.h"

typedef struct {
    double advance;
    double acceleration_distance;
    double retention;
} ParticleFactors;

typedef struct {
    double position;
    double velocity;
} ParticleAxis;

ParticleFactors particle_factors(double drag, double seconds);
bool particle_collide_axis(ParticleAxis *axis, double minimum, double maximum, double acceleration,
                            double drag, double seconds, ParticleCollision collision);

#endif
