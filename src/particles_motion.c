#include "particles_motion.h"

#include <math.h>

ParticleFactors particle_factors(double drag, double seconds)
{
    if (drag == 0) {
        return (ParticleFactors){seconds, seconds * seconds * 0.5, 1};
    }
    double exponent = drag * seconds;
    double advance = -expm1(-exponent) / drag;
    double distance = exponent < 1e-4 ?
        seconds * seconds * (0.5 - exponent / 6 + exponent * exponent / 24) :
        (seconds - advance) / drag;
    return (ParticleFactors){advance, distance, exp(-exponent)};
}

static ParticleAxis step_axis(ParticleAxis axis, double acceleration, double drag, double seconds)
{
    ParticleFactors step = particle_factors(drag, seconds);
    return (ParticleAxis){
        axis.position + axis.velocity * step.advance + acceleration * step.acceleration_distance,
        axis.velocity * step.retention + acceleration * step.advance,
    };
}

static double change_time(ParticleAxis axis, double acceleration, double drag, double seconds)
{
    if (axis.velocity * acceleration >= 0) {
        return seconds;
    }
    double time = drag == 0 ? -axis.velocity / acceleration : log1p(-axis.velocity * drag / acceleration) / drag;
    return fmin(seconds, time);
}

static bool outside(double position, double min, double max)
{
    return position < min || position > max;
}

static bool hits_edge(ParticleAxis axis, double minimum, double maximum)
{
    return outside(axis.position, minimum, maximum) ||
           (axis.position == minimum && axis.velocity < 0) || (axis.position == maximum && axis.velocity > 0);
}

static void fold_axis(ParticleAxis *axis, double minimum, double maximum, double seconds)
{
    double finish = axis->position + axis->velocity * seconds;
    if (finish > minimum && finish < maximum) {
        axis->position = finish;
        return;
    }
    double length = maximum - minimum;
    double period = length * 2;
    double offset = fmod(finish - minimum, period);
    if (offset < 0) {
        offset += period;
    }
    if (offset == 0) {
        axis->position = minimum;
        axis->velocity = fabs(axis->velocity);
    } else if (offset == length) {
        axis->position = maximum;
        axis->velocity = -fabs(axis->velocity);
    } else if (offset > length) {
        axis->position = maximum - (offset - length);
        axis->velocity = -axis->velocity;
    } else {
        axis->position = minimum + offset;
    }
}

bool particle_collide_axis(ParticleAxis *axis, double minimum, double maximum, double acceleration,
                            double drag, double seconds, ParticleCollision collision)
{
    if (outside(axis->position, minimum, maximum)) {
        if (collision.mode == PARTICLE_COLLISION_KILL) {
            return false;
        }
        axis->position = fmin(maximum, fmax(minimum, axis->position));
    }
    if (collision.mode == PARTICLE_COLLISION_BOUNCE && collision.restitution == 1 && acceleration == 0 && drag == 0) {
        fold_axis(axis, minimum, maximum, seconds);
        return true;
    }
    for (unsigned impact = 0; seconds > 0 && impact < 64; ++impact) {
        bool lower = axis->position == minimum && axis->velocity <= 0;
        bool upper = axis->position == maximum && axis->velocity >= 0;
        if (lower || upper) {
            bool pressed = lower ? acceleration < 0 : acceleration > 0;
            if (axis->velocity == 0 && pressed) {
                return collision.mode == PARTICLE_COLLISION_BOUNCE;
            }
            if (axis->velocity != 0) {
                if (collision.mode == PARTICLE_COLLISION_KILL) {
                    return false;
                }
                axis->velocity *= -collision.restitution;
                if (axis->velocity == 0 && pressed) {
                    return true;
                }
            }
        }
        double start = 0, end = change_time(*axis, acceleration, drag, seconds);
        ParticleAxis edge = step_axis(*axis, acceleration, drag, end);
        if (!hits_edge(edge, minimum, maximum)) {
            if (end == seconds) {
                *axis = edge;
                return true;
            }
            start = end;
            end = seconds;
            edge = step_axis(*axis, acceleration, drag, end);
            if (!hits_edge(edge, minimum, maximum)) {
                *axis = edge;
                return true;
            }
        }
        if (collision.mode == PARTICLE_COLLISION_KILL) {
            return false;
        }
        bool below = edge.position <= minimum;
        double boundary = below ? minimum : maximum;
        for (unsigned i = 0; i < 48; ++i) {
            double middle = start + (end - start) * 0.5;
            double position = step_axis(*axis, acceleration, drag, middle).position;
            if (below ? position < boundary : position > boundary) {
                end = middle;
            } else {
                start = middle;
            }
        }
        ParticleAxis contact = step_axis(*axis, acceleration, drag, end);
        axis->position = boundary;
        axis->velocity = -contact.velocity * collision.restitution;
        seconds -= end;
    }
    if (seconds > 0) {
        axis->velocity = 0;
    }
    return true;
}

bool particles_collision_mode(Text name, ParticleCollisionMode *result)
{
    if (text_equal(name, text_from_cstr("off"))) {
        *result = PARTICLE_COLLISION_OFF;
    } else if (text_equal(name, text_from_cstr("bounce"))) {
        *result = PARTICLE_COLLISION_BOUNCE;
    } else if (text_equal(name, text_from_cstr("kill"))) {
        *result = PARTICLE_COLLISION_KILL;
    } else {
        return false;
    }
    return true;
}
