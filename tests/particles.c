#include "particles.h"

#include <math.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "particle check failed at line %d: %s\n", __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static ParticleEmitter *manual(ParticleSystem *system, size_t capacity, uint64_t seed)
{
    ParticleEmitter *emitter;
    GameClock clock = {0};
    CHECK(particles_create(system, (int64_t)capacity, (Vec2){0, 0}, seed, false, false, false, &clock, &emitter) == NULL);
    return emitter;
}

static void verify_emission_shapes(void)
{
    ParticleSystem system = {0};
    ParticleEmitter *emitter = manual(&system, 10000, UINT64_C(79812));
    Rect region = {-2, -4, 8, 12};
    CHECK(particles_set_shape(emitter, PARTICLE_RECT, region, 0, NULL, 0) == NULL);
    size_t count;
    CHECK(particles_burst(emitter, 10000, &count) == NULL && count == 10000);
    Vec2 sum = {0};
    for (size_t i = 0; i < count; ++i) {
        ParticleState particle;
        CHECK(particles_peek(emitter, (int64_t)i, &particle));
        CHECK(particle.position.x >= -2 && particle.position.x < 6 && particle.position.y >= -4 && particle.position.y < 8);
        sum.x += particle.position.x;
        sum.y += particle.position.y;
    }
    CHECK(fabs(sum.x / 10000 - 2) < 0.1 && fabs(sum.y / 10000 - 2) < 0.1);
    particles_clear(emitter);

    CHECK(particles_set_shape(emitter, PARTICLE_CIRCLE, region, 5, NULL, 0) == NULL);
    CHECK(particles_burst(emitter, 10000, &count) == NULL && count == 10000);
    double square_sum = 0;
    for (size_t i = 0; i < count; ++i) {
        ParticleState particle;
        CHECK(particles_peek(emitter, (int64_t)i, &particle));
        double square = particle.position.x * particle.position.x + particle.position.y * particle.position.y;
        CHECK(square <= 25);
        square_sum += square;
    }
    CHECK(fabs(square_sum / 10000 - 12.5) < 0.25);
    particles_clear(emitter);

    const Vec2 concave[] = {{0, 0}, {4, 0}, {4, 1}, {1, 1}, {1, 3}, {0, 3}};
    CHECK(particles_set_shape(emitter, PARTICLE_POLYGON, region, 0, concave, 6) == NULL);
    CHECK(particles_burst(emitter, 10000, &count) == NULL && count == 10000);
    size_t upper = 0;
    for (size_t i = 0; i < count; ++i) {
        ParticleState particle;
        CHECK(particles_peek(emitter, (int64_t)i, &particle));
        CHECK(particle.position.x >= 0 && particle.position.x <= 4 && particle.position.y >= 0 && particle.position.y <= 3);
        if (particle.position.y > 1) {
            CHECK(particle.position.x <= 1);
            ++upper;
        }
    }
    CHECK(upper > 3100 && upper < 3550);
    const Vec2 crossed[] = {{0, 0}, {2, 2}, {0, 2}, {2, 0}};
    CHECK(particles_set_shape(emitter, PARTICLE_POLYGON, region, 0, crossed, 4) != NULL);
    particles_destroy(emitter);
}

static void verify_drag_and_clock(void)
{
    ParticleSystem system = {0};
    ParticleEmitter *emitter = manual(&system, 8, 0);
    ParticleMotion motion = particles_motion(emitter);
    motion.lifetime = (Vec2){2, 2};
    motion.speed = (Vec2){12, 12};
    motion.acceleration = (Vec2){0, 4};
    motion.drag = 2;
    CHECK(particles_set_motion(emitter, motion) == NULL);
    size_t count;
    CHECK(particles_burst(emitter, 1, &count) == NULL && count == 1);
    CHECK(particles_update(emitter, 0.5) == NULL);
    ParticleState particle;
    CHECK(particles_peek(emitter, 0, &particle));
    double retention = exp(-1);
    CHECK(fabs(particle.velocity.x - 12 * retention) < 1e-12);
    CHECK(fabs(particle.velocity.y - 2 * (1 - retention)) < 1e-12);
    CHECK(fabs(particle.position.x - 6 * (1 - retention)) < 1e-12);
    CHECK(fabs(particle.position.y - retention) < 1e-12);
    particles_destroy(emitter);

    emitter = manual(&system, 8, 0);
    CHECK(particles_set_rate(emitter, 8) == NULL);
    CHECK(particles_start(emitter, 0.5, true) == NULL);
    CHECK(particles_update(emitter, 0.25) == NULL && particles_count(emitter) == 2);
    CHECK(particles_peek(emitter, 0, &particle) && particle.age == 0.125);
    CHECK(particles_update(emitter, 0.375) == NULL && particles_count(emitter) == 4);
    CHECK(!particles_emitting(emitter));
    CHECK(particles_peek(emitter, 3, &particle) && particle.age == 0.125);
    CHECK(particles_update(emitter, 0.875) == NULL && particles_count(emitter) == 0);
    particles_destroy(emitter);
}

static void verify_large_pool(void)
{
    const size_t total = 100000;
    ParticleSystem system = {0};
    ParticleEmitter *emitter = manual(&system, total, 1729);
    ParticleMotion motion = particles_motion(emitter);
    motion.lifetime = (Vec2){3, 3};
    motion.speed = (Vec2){25, 95};
    motion.spread = 360;
    motion.acceleration = (Vec2){0, 60};
    CHECK(particles_set_motion(emitter, motion) == NULL && particles_capacity(emitter) == total);
    size_t count;
    CHECK(particles_burst(emitter, 200000, &count) == NULL && count == total);
    ParticleState initial, current;
    CHECK(particles_peek(emitter, 99, &initial));
    for (unsigned step = 0; step < 120; ++step) {
        CHECK(particles_update(emitter, 0.015625) == NULL);
    }
    CHECK(particles_count(emitter) == total && particles_peek(emitter, 99, &current));
    CHECK(current.age == 1.875 && current.lifetime == 3);
    CHECK(fabs(current.position.x - initial.velocity.x * 1.875) < 1e-9);
    CHECK(fabs(current.position.y - (initial.velocity.y * 1.875 + 30 * 1.875 * 1.875)) < 1e-9);
    CHECK(particles_update(emitter, 1.125) == NULL && particles_count(emitter) == 0);
    particles_seed(emitter, 1729);
    CHECK(particles_burst(emitter, 100, &count) == NULL && count == 100);
    CHECK(particles_peek(emitter, 99, &current));
    CHECK(current.velocity.x == initial.velocity.x && current.velocity.y == initial.velocity.y);
    particles_destroy(emitter);
}

static void verify_collisions_and_trail_reuse(void)
{
    ParticleSystem system = {0};
    ParticleEmitter *emitter = manual(&system, 2, 0);
    ParticleMotion motion = particles_motion(emitter);
    motion.lifetime = (Vec2){2, 2};
    motion.speed = (Vec2){27, 27};
    CHECK(particles_set_motion(emitter, motion) == NULL);
    CHECK(particles_set_position(emitter, (Vec2){5, 5}) == NULL);
    ParticleCollision collision = {{0, 0, 10, 10}, 1, PARTICLE_COLLISION_BOUNCE};
    CHECK(particles_set_collision(emitter, collision) == NULL);
    CHECK(particles_set_trail(emitter, 8, 0.125, 2) == NULL);
    size_t count;
    CHECK(particles_burst(emitter, 2, &count) == NULL && count == 2);
    CHECK(particles_update(emitter, 1) == NULL);
    ParticleState state;
    CHECK(particles_peek(emitter, 0, &state));
    CHECK(state.position.x == 8 && state.velocity.x == -27 && state.position.y == 5);
    CHECK(particles_update(emitter, 1) == NULL && particles_count(emitter) == 0);

    motion.speed = (Vec2){4, 4};
    collision.restitution = 0.5;
    CHECK(particles_set_position(emitter, (Vec2){9, 5}) == NULL);
    CHECK(particles_set_motion(emitter, motion) == NULL);
    CHECK(particles_set_collision(emitter, collision) == NULL);
    CHECK(particles_burst(emitter, 2, &count) == NULL && count == 2);
    CHECK(particles_update(emitter, 0.75) == NULL);
    CHECK(particles_peek(emitter, 0, &state));
    CHECK(fabs(state.position.x - 9) < 1e-12 && fabs(state.velocity.x + 2) < 1e-12 && state.position.y == 5);
    CHECK(particles_set_trail(emitter, 2, 0.2, 1) == NULL);
    particles_clear(emitter);

    collision.mode = PARTICLE_COLLISION_KILL;
    motion.speed = (Vec2){20, 20};
    motion.acceleration = (Vec2){-40, 0};
    CHECK(particles_set_motion(emitter, motion) == NULL);
    CHECK(particles_set_collision(emitter, collision) == NULL);
    CHECK(particles_burst(emitter, 2, &count) == NULL && count == 2);
    CHECK(particles_update(emitter, 1) == NULL && particles_count(emitter) == 0);
    CHECK(particles_set_position(emitter, (Vec2){11, 5}) == NULL);
    CHECK(particles_burst(emitter, 2, &count) == NULL && count == 0);
    CHECK(particles_set_position(emitter, (Vec2){5, 5}) == NULL);
    CHECK(particles_burst(emitter, 2, &count) == NULL && count == 2);
    CHECK(particles_set_trail(emitter, 0, 0, 0) == NULL);
    particles_destroy(emitter);
}

int main(void)
{
    verify_emission_shapes();
    verify_drag_and_clock();
    verify_large_pool();
    verify_collisions_and_trail_reuse();
    puts("verified emitter distributions, scheduled births, drag, swept collisions, trail reuse and 120 updates of 100,000 particles");
    return EXIT_SUCCESS;
}
