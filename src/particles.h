#ifndef BLIT_PARTICLES_H
#define BLIT_PARTICLES_H

#include "game_clock.h"
#include "random_state.h"
#include "animation.h"
#include "camera.h"
#include "graphics.h"

typedef struct ParticleEmitter ParticleEmitter;

typedef struct {
    ParticleEmitter *emitters;
} ParticleSystem;

typedef enum { PARTICLE_POINT, PARTICLE_RECT, PARTICLE_CIRCLE, PARTICLE_POLYGON } ParticleShape;
typedef enum { PARTICLE_VISUAL_RECT, PARTICLE_VISUAL_CIRCLE } ParticlePrimitive;
typedef enum { PARTICLE_COLLISION_OFF, PARTICLE_COLLISION_BOUNCE, PARTICLE_COLLISION_KILL } ParticleCollisionMode;

typedef struct {
    Rect bounds;
    double restitution;
    ParticleCollisionMode mode;
} ParticleCollision;

typedef struct {
    Vec2 lifetime;
    Vec2 speed;
    Vec2 rotation;
    Vec2 spin;
    Vec2 acceleration;
    double direction;
    double spread;
    double drag;
} ParticleMotion;

typedef struct {
    Vec2 position;
    Vec2 velocity;
    double age;
    double lifetime;
    double rotation;
} ParticleState;

typedef struct {
    ParticlePrimitive primitive;
    Vec2 size;
    uint32_t color;
    GpuBlend blend;
} ParticleStyle;

typedef struct {
    const Image *image;
    AnimationDef *animation;
    Text clip;
} ParticleVisualSpec;

typedef struct {
    double position;
    double size;
    uint32_t color;
} ParticleStop;

enum { PARTICLE_POLYGON_LIMIT = 128, PARTICLE_VISUAL_LIMIT = 256, PARTICLE_CURVE_LIMIT = 64 };

bool particles_shape(Text name, ParticleShape *result);
const char *particles_create(ParticleSystem *system, int64_t capacity, Vec2 position, uint64_t seed,
                              bool automatic, bool unscaled, bool local, const GameClock *clock, ParticleEmitter **result);
void particles_destroy(ParticleEmitter *emitter);
const char *particles_set_shape(ParticleEmitter *emitter, ParticleShape shape, Rect rectangle, double radius,
                                const Vec2 *polygon, size_t count);
const char *particles_set_rate(ParticleEmitter *emitter, double rate);
ParticleMotion particles_motion(const ParticleEmitter *emitter);
const char *particles_set_motion(ParticleEmitter *emitter, ParticleMotion motion);
const char *particles_set_position(ParticleEmitter *emitter, Vec2 position);
Vec2 particles_position(const ParticleEmitter *emitter);
void particles_seed(ParticleEmitter *emitter, uint64_t seed);
const char *particles_start(ParticleEmitter *emitter, double seconds, bool timed);
void particles_stop(ParticleEmitter *emitter);
void particles_clear(ParticleEmitter *emitter);
bool particles_emitting(const ParticleEmitter *emitter);
size_t particles_count(const ParticleEmitter *emitter);
size_t particles_capacity(const ParticleEmitter *emitter);
const char *particles_burst(ParticleEmitter *emitter, int64_t requested, size_t *spawned);
bool particles_peek(const ParticleEmitter *emitter, int64_t index, ParticleState *result);
const char *particles_update(ParticleEmitter *emitter, double seconds);
const char *particles_sync(ParticleEmitter *emitter, const GameClock *clock);
const char *particles_tick(ParticleSystem *system, const GameClock *clock);
bool particles_primitive(Text name, ParticlePrimitive *result);
ParticleStyle particles_style(const ParticleEmitter *emitter);
const char *particles_set_style(ParticleEmitter *emitter, ParticleStyle style);
const char *particles_set_visuals(ParticleEmitter *emitter, const ParticleVisualSpec *sources, size_t count);
const char *particles_set_curve(ParticleEmitter *emitter, const ParticleStop *stops, size_t count);
const char *particles_draw(ParticleEmitter *emitter, Graphics *graphics, const CameraTransform *camera);
size_t particles_drawn(const ParticleEmitter *emitter);
bool particles_collision_mode(Text name, ParticleCollisionMode *result);
const char *particles_set_collision(ParticleEmitter *emitter, ParticleCollision collision);
const char *particles_set_trail(ParticleEmitter *emitter, int64_t samples, double interval, double width);

#endif
