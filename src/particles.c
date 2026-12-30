#include "particles_shape.h"
#include "particles_motion.h"
#include "draw_geometry.h"
#include "game_value.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { PARTICLE_CAPACITY_LIMIT = 1048576, PARTICLE_TRAIL_LIMIT = 32, PARTICLE_TRAIL_STORAGE_LIMIT = 8388608 };

typedef struct {
    ParticleState state;
    double spin;
    double trail_time;
    uint32_t visual;
    uint32_t trail_slot;
    uint8_t trail_head;
    uint8_t trail_count;
} Particle;

typedef struct {
    Vec2 displacement;
    Vec2 velocity;
    double advance;
    double retention;
    double seconds;
} MotionStep;

typedef struct {
    Image *image;
    AnimationDef *animation;
    size_t clip;
    Vec2 size;
} ParticleVisual;

struct ParticleEmitter {
    ParticleSystem *system;
    ParticleEmitter *previous;
    ParticleEmitter *next;
    Particle *pool;
    EmissionShape shape;
    ParticleMotion motion;
    ParticleCollision collision;
    ParticleStyle style;
    ParticleVisual *visuals;
    ParticleStop *curve;
    Vec2 *trails;
    uint32_t *free_trails;
    RandomState random;
    Vec2 position;
    size_t active;
    size_t capacity;
    size_t visual_count;
    size_t curve_count;
    size_t drawn;
    size_t trail_points;
    size_t free_trail_count;
    long double synced;
    double rate;
    double phase;
    double remaining;
    double trail_interval;
    double trail_width;
    bool emitting;
    bool timed;
    bool automatic;
    bool unscaled;
    bool local;
};

static bool valid_position(Vec2 vector, double limit)
{
    return fabs(vector.x) <= limit && fabs(vector.y) <= limit;
}

static bool valid_range(Vec2 range, double lower, double upper)
{
    return range.x >= lower && range.x <= range.y && range.y <= upper;
}

static double sample_range(RandomState *state, Vec2 range)
{
    return range.x == range.y ? range.x : range.x + (range.y - range.x) * random_fraction(state);
}

const char *particles_create(ParticleSystem *system, int64_t capacity, Vec2 position, uint64_t seed,
                              bool automatic, bool unscaled, bool local, const GameClock *clock, ParticleEmitter **result)
{
    if (capacity < 1 || capacity > PARTICLE_CAPACITY_LIMIT || !valid_position(position, 1e9)) {
        return "particle capacity must be in 1..1048576 and position must be within the world range";
    }
    ParticleEmitter *emitter = calloc(1, sizeof *emitter);
    if (!emitter) {
        return "out of memory creating particle emitter";
    }
    emitter->pool = malloc((size_t)capacity * sizeof *emitter->pool);
    if (!emitter->pool) {
        free(emitter);
        return "out of memory reserving particle pool";
    }
    emitter->capacity = (size_t)capacity;
    emitter->position = position;
    emitter->motion.lifetime = (Vec2){1, 1};
    emitter->style = (ParticleStyle){PARTICLE_VISUAL_RECT, {1, 1}, UINT32_MAX, BLEND_ALPHA};
    emitter->random = random_seed(seed);
    emitter->automatic = automatic;
    emitter->unscaled = unscaled;
    emitter->local = local;
    if (automatic) {
        emitter->synced = game_clock_elapsed(clock, !unscaled);
        emitter->system = system;
        emitter->next = system->emitters;
        if (emitter->next) {
            emitter->next->previous = emitter;
        }
        system->emitters = emitter;
    }
    *result = emitter;
    return NULL;
}

static void destroy_visuals(ParticleVisual *visuals, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        image_destroy(visuals[i].image);
        animation_release(visuals[i].animation);
    }
    free(visuals);
}

void particles_destroy(ParticleEmitter *emitter)
{
    if (!emitter) {
        return;
    }
    if (emitter->previous) {
        emitter->previous->next = emitter->next;
    } else if (emitter->system) {
        emitter->system->emitters = emitter->next;
    }
    if (emitter->next) {
        emitter->next->previous = emitter->previous;
    }
    free(emitter->shape.triangles);
    destroy_visuals(emitter->visuals, emitter->visual_count);
    free(emitter->curve);
    free(emitter->trails);
    free(emitter->free_trails);
    free(emitter->pool);
    free(emitter);
}

const char *particles_set_shape(ParticleEmitter *emitter, ParticleShape shape, Rect rectangle, double radius,
                                const Vec2 *polygon, size_t count)
{
    EmissionShape replacement;
    const char *failure = particle_shape_create(shape, rectangle, radius, polygon, count, &replacement);
    if (!failure) {
        free(emitter->shape.triangles);
        emitter->shape = replacement;
    }
    return failure;
}

const char *particles_set_rate(ParticleEmitter *emitter, double rate)
{
    if (!(rate >= 0 && rate <= 1e6)) {
        return "particle rate must be in 0..1000000 particles per second";
    }
    emitter->rate = rate;
    return NULL;
}

ParticleMotion particles_motion(const ParticleEmitter *emitter)
{
    return emitter->motion;
}

const char *particles_set_motion(ParticleEmitter *emitter, ParticleMotion motion)
{
    if (!valid_range(motion.lifetime, 1e-6, 3600) || !valid_range(motion.speed, 0, 1e6) ||
        !valid_range(motion.rotation, -1e6, 1e6) || !valid_range(motion.spin, -1e6, 1e6) ||
        !valid_position(motion.acceleration, 1e6) || !isfinite(motion.direction) ||
        !(motion.spread >= 0 && motion.spread <= 360) || !(motion.drag >= 0 && motion.drag <= 1000)) {
        return "invalid particle motion range, acceleration, spread or drag";
    }
    motion.direction = remainder(motion.direction, 360);
    emitter->motion = motion;
    return NULL;
}

const char *particles_set_position(ParticleEmitter *emitter, Vec2 position)
{
    if (!valid_position(position, 1e9)) {
        return "particle emitter position exceeds the supported world range";
    }
    emitter->position = position;
    return NULL;
}

Vec2 particles_position(const ParticleEmitter *emitter)
{
    return emitter->position;
}

void particles_seed(ParticleEmitter *emitter, uint64_t seed)
{
    emitter->random = random_seed(seed);
}

const char *particles_start(ParticleEmitter *emitter, double seconds, bool timed)
{
    if (timed && !(seconds >= 0 && seconds <= 1e9)) {
        return "particle emission duration must be in 0..1000000000 seconds";
    }
    emitter->timed = timed;
    emitter->remaining = seconds;
    emitter->emitting = !timed || seconds > 0;
    emitter->phase = 0;
    return NULL;
}

void particles_stop(ParticleEmitter *emitter)
{
    emitter->emitting = false;
    emitter->phase = 0;
}

void particles_clear(ParticleEmitter *emitter)
{
    if (emitter->trail_points) {
        for (size_t i = 0; i < emitter->active; ++i) {
            emitter->free_trails[emitter->free_trail_count++] = emitter->pool[i].trail_slot;
        }
    }
    emitter->active = 0;
}

bool particles_emitting(const ParticleEmitter *emitter)
{
    return emitter->emitting;
}

size_t particles_count(const ParticleEmitter *emitter)
{
    return emitter->active;
}

size_t particles_capacity(const ParticleEmitter *emitter)
{
    return emitter->capacity;
}

static MotionStep motion_step(const ParticleMotion *motion, double seconds)
{
    ParticleFactors factors = particle_factors(motion->drag, seconds);
    Vec2 displacement = {motion->acceleration.x * factors.acceleration_distance,
                         motion->acceleration.y * factors.acceleration_distance};
    Vec2 velocity = {motion->acceleration.x * factors.advance, motion->acceleration.y * factors.advance};
    return (MotionStep){displacement, velocity, factors.advance, factors.retention, seconds};
}

static bool remains_inside(ParticleAxis start, ParticleAxis end, double minimum, double maximum)
{
    /* Constant acceleration with linear drag can reverse velocity only once. */
    return start.position >= minimum && start.position <= maximum && end.position > minimum && end.position < maximum &&
           end.velocity * start.velocity >= 0;
}

static bool advance_particle(const ParticleEmitter *emitter, Particle *particle, const MotionStep *step)
{
    ParticleState *state = &particle->state;
    ParticleAxis x = {state->position.x + state->velocity.x * step->advance + step->displacement.x,
                      state->velocity.x * step->retention + step->velocity.x};
    ParticleAxis y = {state->position.y + state->velocity.y * step->advance + step->displacement.y,
                      state->velocity.y * step->retention + step->velocity.y};
    if (emitter->collision.mode != PARTICLE_COLLISION_OFF) {
        Rect bounds = emitter->collision.bounds;
        ParticleAxis from_x = {state->position.x, state->velocity.x}, from_y = {state->position.y, state->velocity.y};
        double right = bounds.x + bounds.width, bottom = bounds.y + bounds.height;
        if (!remains_inside(from_x, x, bounds.x, right)) {
            x = from_x;
            if (!particle_collide_axis(&x, bounds.x, right, emitter->motion.acceleration.x,
                                       emitter->motion.drag, step->seconds, emitter->collision)) {
                return false;
            }
        }
        if (!remains_inside(from_y, y, bounds.y, bottom)) {
            y = from_y;
            if (!particle_collide_axis(&y, bounds.y, bottom, emitter->motion.acceleration.y,
                                       emitter->motion.drag, step->seconds, emitter->collision)) {
                return false;
            }
        }
    }
    state->position = (Vec2){x.position, y.position};
    state->velocity = (Vec2){x.velocity, y.velocity};
    state->rotation += particle->spin * step->seconds;
    state->age += step->seconds;
    return true;
}

static void push_trail(ParticleEmitter *emitter, Particle *particle, Vec2 position)
{
    emitter->trails[(size_t)particle->trail_slot * emitter->trail_points + particle->trail_head] = position;
    particle->trail_head = (uint8_t)((particle->trail_head + 1) % emitter->trail_points);
    if (particle->trail_count < emitter->trail_points) {
        ++particle->trail_count;
    }
}

static void begin_trail(ParticleEmitter *emitter, Particle *particle, uint32_t slot, Vec2 start)
{
    particle->trail_slot = slot;
    particle->trail_time = 0;
    particle->trail_head = 0;
    particle->trail_count = 0;
    push_trail(emitter, particle, start);
}

static void sample_trail(ParticleEmitter *emitter, Particle *particle, Vec2 previous, double seconds)
{
    double passed = particle->trail_time + seconds;
    double intervals = floor(passed / emitter->trail_interval);
    particle->trail_time = fmax(0, passed - intervals * emitter->trail_interval);
    if (intervals < 1) {
        return;
    }
    size_t count = (size_t)fmin(intervals, (double)emitter->trail_points);
    Vec2 position = particle->state.position;
    while (count) {
        double age = particle->trail_time + (double)--count * emitter->trail_interval;
        double ratio = fmax(0, fmin(1, 1 - age / seconds));
        Vec2 point = {previous.x + (position.x - previous.x) * ratio,
                      previous.y + (position.y - previous.y) * ratio};
        push_trail(emitter, particle, point);
    }
}

static void spawn(ParticleEmitter *emitter, double age)
{
    ParticleMotion *motion = &emitter->motion;
    RandomState *random = &emitter->random;
    double lifetime = sample_range(random, motion->lifetime);
    if (age >= lifetime) {
        return;
    }
    Vec2 position = particle_shape_sample(&emitter->shape, random);
    if (!emitter->local) {
        position.x += emitter->position.x;
        position.y += emitter->position.y;
    }
    double speed = sample_range(random, motion->speed);
    double angle = motion->direction;
    if (motion->spread > 0) {
        angle += (random_fraction(random) - 0.5) * motion->spread;
    }
    angle *= 0.01745329251994329577;
    Particle particle = {.state = {.position = position, .velocity = {speed * cos(angle), speed * sin(angle)},
        .lifetime = lifetime, .rotation = sample_range(random, motion->rotation)}};
    particle.spin = sample_range(random, motion->spin);
    particle.visual = (uint32_t)(random_next(random) >> 32);
    if (emitter->collision.mode != PARTICLE_COLLISION_OFF) {
        MotionStep step = motion_step(motion, 0);
        if (!advance_particle(emitter, &particle, &step)) {
            return;
        }
    }
    Vec2 previous = particle.state.position;
    if (age > 0) {
        MotionStep step = motion_step(motion, age);
        if (!advance_particle(emitter, &particle, &step)) {
            return;
        }
    }
    if (emitter->trail_points) {
        uint32_t slot = emitter->free_trails[--emitter->free_trail_count];
        begin_trail(emitter, &particle, slot, previous);
        if (age > 0) {
            sample_trail(emitter, &particle, previous, age);
        }
    }
    emitter->pool[emitter->active++] = particle;
}

const char *particles_burst(ParticleEmitter *emitter, int64_t requested, size_t *spawned)
{
    if (requested < 0 || requested > PARTICLE_CAPACITY_LIMIT) {
        return "particle burst count must be in 0..1048576";
    }
    size_t available = emitter->capacity - emitter->active;
    size_t count = (size_t)requested < available ? (size_t)requested : available;
    size_t initial = emitter->active;
    for (size_t i = 0; i < count; ++i) {
        spawn(emitter, 0);
    }
    *spawned = emitter->active - initial;
    return NULL;
}

bool particles_peek(const ParticleEmitter *emitter, int64_t index, ParticleState *result)
{
    if (index < 0 || (uint64_t)index >= emitter->active) {
        return false;
    }
    *result = emitter->pool[index].state;
    if (emitter->local) {
        result->position.x += emitter->position.x;
        result->position.y += emitter->position.y;
    }
    return true;
}

static void advance_pool(ParticleEmitter *emitter, double seconds)
{
    MotionStep step = motion_step(&emitter->motion, seconds);
    size_t alive = 0;
    for (size_t i = 0; i < emitter->active; ++i) {
        Particle *particle = emitter->pool + i;
        Vec2 previous = particle->state.position;
        if (particle->state.age + seconds < particle->state.lifetime && advance_particle(emitter, particle, &step)) {
            if (emitter->trail_points) {
                sample_trail(emitter, particle, previous, seconds);
            }
            if (alive != i) {
                emitter->pool[alive] = *particle;
            }
            ++alive;
        } else if (emitter->trail_points) {
            emitter->free_trails[emitter->free_trail_count++] = particle->trail_slot;
        }
    }
    emitter->active = alive;
}

static void advance_emission(ParticleEmitter *emitter, double seconds)
{
    if (!emitter->emitting) {
        return;
    }
    double duration = seconds;
    if (emitter->timed) {
        duration = fmin(seconds, emitter->remaining);
        emitter->remaining -= duration;
        emitter->emitting = emitter->remaining > 0;
    }
    if (emitter->rate == 0) {
        return;
    }
    double events = emitter->rate * duration + emitter->phase;
    double whole = floor(events);
    emitter->phase = events - whole;
    size_t available = emitter->capacity - emitter->active;
    if (whole == 0 || !available) {
        return;
    }
    double last_age = seconds - duration + emitter->phase / emitter->rate;
    double useful = ceil(fmax(0, emitter->motion.lifetime.y - last_age) * emitter->rate);
    size_t count = (size_t)fmin(fmin(whole, useful), (double)available);
    while (count) {
        double age = last_age + (double)--count / emitter->rate;
        spawn(emitter, age);
    }
}

static void advance(ParticleEmitter *emitter, double seconds)
{
    if (seconds > 0) {
        advance_pool(emitter, seconds);
        advance_emission(emitter, seconds);
    }
}

const char *particles_update(ParticleEmitter *emitter, double seconds)
{
    if (emitter->automatic || !(seconds >= 0 && seconds <= 1e9)) {
        return emitter->automatic ? "manual particle updates require automatic = false" : "invalid particle update duration";
    }
    advance(emitter, seconds);
    return NULL;
}

const char *particles_sync(ParticleEmitter *emitter, const GameClock *clock)
{
    if (!emitter->automatic) {
        return NULL;
    }
    long double now = game_clock_elapsed(clock, !emitter->unscaled);
    double seconds = (double)((now - emitter->synced) / 1e9L);
    if (!(seconds >= 0 && seconds <= 1e9)) {
        return "particle clock exceeds the supported range";
    }
    emitter->synced = now;
    advance(emitter, seconds);
    return NULL;
}

const char *particles_tick(ParticleSystem *system, const GameClock *clock)
{
    for (ParticleEmitter *emitter = system->emitters; emitter; emitter = emitter->next) {
        const char *failure = particles_sync(emitter, clock);
        if (failure) {
            return failure;
        }
    }
    return NULL;
}

ParticleStyle particles_style(const ParticleEmitter *emitter)
{
    return emitter->style;
}

const char *particles_set_style(ParticleEmitter *emitter, ParticleStyle style)
{
    if ((unsigned)style.blend >= BLEND_MODE_COUNT ||
        !(style.size.x >= 0 && style.size.y >= 0 && valid_position(style.size, 1e4))) {
        return "particle drawing needs a supported blend and sizes in 0..10000";
    }
    if (style.primitive == PARTICLE_VISUAL_CIRCLE && style.size.x != style.size.y) {
        return "circle particle dimensions must be equal";
    }
    emitter->style = style;
    return NULL;
}

const char *particles_set_visuals(ParticleEmitter *emitter, const ParticleVisualSpec *sources, size_t count)
{
    if (count > PARTICLE_VISUAL_LIMIT) {
        return "particle emitter supports up to 256 visual sources";
    }
    ParticleVisual *visuals = count ? calloc(count, sizeof *visuals) : NULL;
    if (count && !visuals) {
        return "out of memory creating particle visual choices";
    }
    const char *failure = NULL;
    for (size_t i = 0; i < count && !failure; ++i) {
        ParticleVisual *visual = visuals + i;
        const ParticleVisualSpec *source = sources + i;
        if (source->image) {
            failure = image_clone(source->image, &visual->image);
        } else if (source->animation && animation_editable(source->animation)) {
            failure = "particle visuals require a stable sheet animation definition";
        } else if (source->animation && animation_clip_index(source->animation, source->clip, &visual->clip)) {
            visual->animation = source->animation;
            animation_retain(visual->animation);
        } else {
            failure = "particle visual needs an image or an animation containing the chosen clip";
        }
        if (!failure) {
            ImageView size = image_view(visual->image ? visual->image : animation_sample(visual->animation, visual->clip, 0));
            visual->size = (Vec2){size.width, size.height};
        }
    }
    if (failure) {
        destroy_visuals(visuals, count);
    } else {
        destroy_visuals(emitter->visuals, emitter->visual_count);
        emitter->visuals = visuals;
        emitter->visual_count = count;
    }
    return failure;
}

const char *particles_set_curve(ParticleEmitter *emitter, const ParticleStop *stops, size_t count)
{
    if (count > PARTICLE_CURVE_LIMIT || (count && stops[0].position != 0) ||
        (count > 1 && stops[count - 1].position != 1)) {
        return "particle curve needs up to 64 stops spanning normalized lifetime";
    }
    for (size_t i = 0; i < count; ++i) {
        if (!(stops[i].size >= 0 && stops[i].size <= 100) ||
            (i && !(stops[i].position > stops[i - 1].position))) {
            return "particle stops need increasing positions and size multipliers in 0..100";
        }
    }
    ParticleStop *copy = NULL;
    if (count) {
        copy = malloc(count * sizeof *copy);
        if (!copy) {
            return "out of memory copying particle lifetime curve";
        }
        memcpy(copy, stops, count * sizeof *copy);
    }
    free(emitter->curve);
    emitter->curve = copy;
    emitter->curve_count = count;
    return NULL;
}

static ParticleStop sample_curve(const ParticleEmitter *emitter, const ParticleState *state)
{
    if (!emitter->curve_count) {
        return (ParticleStop){0, 1, emitter->style.color};
    }
    ParticleStop sampled = emitter->curve[0];
    if (emitter->curve_count > 1) {
        double position = state->age / state->lifetime;
        size_t first = 1, last = emitter->curve_count - 1;
        while (first < last) {
            size_t middle = first + (last - first) / 2;
            if (position < emitter->curve[middle].position) {
                last = middle;
            } else {
                first = middle + 1;
            }
        }
        ParticleStop a = emitter->curve[first - 1], b = emitter->curve[first];
        double ratio = (position - a.position) / (b.position - a.position);
        sampled = (ParticleStop){position, a.size + (b.size - a.size) * ratio, color_lerp(a.color, b.color, ratio)};
    }
    sampled.color = color_multiply(emitter->style.color, sampled.color);
    return sampled;
}

static const char *draw_particle_rect(Graphics *graphics, Vec2 center, Vec2 half, double rotation, uint32_t color)
{
    if (rotation == 0) {
        return draw_rect(graphics, (Rect){center.x - half.x, center.y - half.y, 2 * half.x, 2 * half.y}, true, 1, color);
    }
    double angle = rotation * 0.01745329251994329577;
    double cosine = cos(angle), sine = sin(angle);
    Vec2 x = {half.x * cosine, half.x * sine}, y = {-half.y * sine, half.y * cosine};
    Vec2 a = {center.x - x.x - y.x, center.y - x.y - y.y};
    Vec2 b = {center.x + x.x - y.x, center.y + x.y - y.y};
    Vec2 c = {center.x + x.x + y.x, center.y + x.y + y.y};
    Vec2 d = {center.x - x.x + y.x, center.y - x.y + y.y};
    Vec2 vertices[] = {a, b, c, a, c, d};
    return graphics_triangles(graphics, vertices, sizeof vertices / sizeof *vertices, color);
}

static const char *draw_particle(const ParticleEmitter *emitter, const Particle *particle, Graphics *graphics,
                                 Rect view, size_t *submitted)
{
    ParticleStop look = sample_curve(emitter, &particle->state);
    Vec2 scale = {emitter->style.size.x * look.size, emitter->style.size.y * look.size};
    if (!(look.color & 255u) || scale.x <= 0 || scale.y <= 0) {
        return NULL;
    }
    const ParticleVisual *visual = NULL;
    Vec2 half = {scale.x * 0.5, scale.y * 0.5};
    if (emitter->visual_count) {
        size_t index = (size_t)(((uint64_t)particle->visual * emitter->visual_count) >> 32);
        visual = emitter->visuals + index;
        half.x *= visual->size.x;
        half.y *= visual->size.y;
    }
    Vec2 position = particle->state.position;
    if (emitter->local) {
        position.x += emitter->position.x;
        position.y += emitter->position.y;
    }
    double rotation = particle->state.rotation;
    double x_extent = rotation == 0 ? half.x : half.x + half.y;
    double y_extent = rotation == 0 ? half.y : x_extent;
    if (position.x + x_extent <= view.x || position.x - x_extent >= view.x + view.width ||
        position.y + y_extent <= view.y || position.y - y_extent >= view.y + view.height) {
        return NULL;
    }
    ++*submitted;
    if (visual) {
        Image *image = visual->image ? visual->image : animation_sample(visual->animation, visual->clip, particle->state.age);
        SpriteDraw options = {.position = position, .scale = scale, .origin = {visual->size.x * 0.5, visual->size.y * 0.5},
                              .rotation = rotation, .tint = look.color};
        return graphics_blit_image(graphics, image, &options);
    }
    if (emitter->style.primitive == PARTICLE_VISUAL_CIRCLE) {
        return draw_circle(graphics, position, half.x, true, 1, look.color);
    }
    return draw_particle_rect(graphics, position, half, rotation, look.color);
}

static bool trail_axis_visible(double a, double b, double margin, double start, double size)
{
    return (a > b ? a : b) + margin > start && (a < b ? a : b) - margin < start + size;
}

static const char *draw_particle_trail(const ParticleEmitter *emitter, const Particle *particle,
                                       Graphics *graphics, Rect view, bool batch)
{
    uint32_t color = sample_curve(emitter, &particle->state).color;
    unsigned alpha = color & 255u;
    if (!alpha) {
        return NULL;
    }
    const Vec2 *points = emitter->trails + (size_t)particle->trail_slot * emitter->trail_points;
    Vec2 offset = emitter->local ? emitter->position : (Vec2){0, 0};
    const size_t count = particle->trail_count;
    const size_t length = emitter->trail_points;
    // The head is the next write slot. Step back by at most one full ring.
    size_t index = particle->trail_head;
    if (index < count) {
        index += length;
    }
    index -= count;
    double margin = emitter->trail_width * 0.5;
    int run = 0;
    size_t last = 0;
    Vec2 a = {points[index].x + offset.x, points[index].y + offset.y};
    for (size_t i = 1; i <= count; ++i) {
        if (++index == length) {
            index = 0;
        }
        Vec2 point = i < count ? points[index] : particle->state.position;
        Vec2 b = {point.x + offset.x, point.y + offset.y};
        if ((a.x != b.x || a.y != b.y) &&
            trail_axis_visible(a.x, b.x, margin, view.x, view.width) &&
            trail_axis_visible(a.y, b.y, margin, view.y, view.height)) {
            // Adjacent horizontal or vertical quads advancing in one direction
            // share an edge but cover distinct pixels. Flush on turns and gaps.
            if (batch) {
                int axis = a.y == b.y ? (a.x < b.x ? 1 : -1) :
                           a.x == b.x ? (a.y < b.y ? 2 : -2) : 0;
                if (axis != run || (run && last + 1 != i)) {
                    const char *failure = graphics_trail_run(graphics, axis != 0);
                    if (failure) return failure;
                    run = axis;
                }
                last = i;
            }
            uint32_t faded = (color & UINT32_C(0xffffff00)) | (uint32_t)(alpha * i / count);
            const char *failure = draw_line(graphics, a, b, emitter->trail_width, faded);
            if (failure) {
                if (run) graphics_trail_run(graphics, false);
                return failure;
            }
        }
        a = b;
    }
    return run ? graphics_trail_run(graphics, false) : NULL;
}

static inline const char *draw_trails(const ParticleEmitter *emitter, Graphics *graphics, Rect view, bool batch)
{
    for (size_t i = 0; i < emitter->active; ++i) {
        const char *failure = draw_particle_trail(emitter, emitter->pool + i, graphics, view, batch);
        if (failure) return failure;
    }
    return NULL;
}

const char *particles_draw(ParticleEmitter *emitter, Graphics *graphics, const CameraTransform *camera)
{
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return "particle drawing requires a window or canvas target";
    }
    GpuBlend previous = graphics_current_blend(graphics);
    const char *failure = graphics_set_blend(graphics, emitter->style.blend);
    if (failure) {
        return failure;
    }
    Rect view = camera_world_bounds(camera, size);
    size_t submitted = 0;
    if (emitter->trail_points) {
        // Select the loop once so ordinary trails keep their simple inner path.
        bool batch_axes = emitter->style.blend == BLEND_ADD && (!camera || camera->sine == 0);
        failure = batch_axes ? draw_trails(emitter, graphics, view, true) :
                               draw_trails(emitter, graphics, view, false);
    }
    for (size_t i = 0; i < emitter->active && !failure; ++i) {
        failure = draw_particle(emitter, emitter->pool + i, graphics, view, &submitted);
    }
    const char *restore = graphics_set_blend(graphics, previous);
    if (!failure && !restore) {
        emitter->drawn = submitted;
    }
    return failure ? failure : restore;
}

size_t particles_drawn(const ParticleEmitter *emitter)
{
    return emitter->drawn;
}

const char *particles_set_collision(ParticleEmitter *emitter, ParticleCollision collision)
{
    if (collision.mode != PARTICLE_COLLISION_OFF) {
        Rect bounds = collision.bounds;
        if (!(collision.restitution >= 0 && collision.restitution <= 1) ||
            !valid_position((Vec2){bounds.x, bounds.y}, 1e9) ||
            !valid_position((Vec2){bounds.x + bounds.width, bounds.y + bounds.height}, 1e9) ||
            !(bounds.width > 0 && bounds.height > 0 && bounds.x + bounds.width > bounds.x &&
              bounds.y + bounds.height > bounds.y)) {
            return "particle collision needs valid bounds and restitution in 0..1";
        }
    }
    emitter->collision = collision;
    return NULL;
}

const char *particles_set_trail(ParticleEmitter *emitter, int64_t samples, double interval, double width)
{
    if (samples < 0 || samples > PARTICLE_TRAIL_LIMIT || samples == 1 ||
        (samples && (!(interval >= 0.000001 && interval <= 60 && width >= 0.001 && width <= 10000) ||
                     emitter->capacity * (size_t)samples > PARTICLE_TRAIL_STORAGE_LIMIT))) {
        return "particle trails need 2..32 samples or zero to disable, a positive interval and width, and a pool within the trail capacity";
    }
    Vec2 *trails = NULL;
    uint32_t *free_trails = NULL;
    if (samples) {
        trails = malloc(emitter->capacity * (size_t)samples * sizeof *trails);
        free_trails = malloc(emitter->capacity * sizeof *free_trails);
        if (!trails || !free_trails) {
            free(trails);
            free(free_trails);
            return "out of memory reserving particle trails";
        }
    }
    free(emitter->trails);
    free(emitter->free_trails);
    emitter->trails = trails;
    emitter->free_trails = free_trails;
    emitter->trail_points = (size_t)samples;
    emitter->trail_interval = interval;
    emitter->trail_width = width;
    emitter->free_trail_count = 0;
    if (samples) {
        for (size_t i = emitter->capacity; i > emitter->active; --i) {
            emitter->free_trails[emitter->free_trail_count++] = (uint32_t)(i - 1);
        }
        for (size_t i = 0; i < emitter->active; ++i) {
            begin_trail(emitter, emitter->pool + i, (uint32_t)i, emitter->pool[i].state.position);
        }
    }
    return NULL;
}
