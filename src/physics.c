#include "physics.h"
#include "runtime_clock.h"
#include "draw_geometry.h"

#include <box2d/box2d.h>

#include <float.h>
#include <math.h>
#include <stdlib.h>

struct PhysicsWorld {
    PhysicsSimulation *simulation;
    PhysicsWorld *previous;
    PhysicsWorld *next;
    b2WorldId id;
    double pixels_per_meter;
    size_t references;
    PhysicsBody *bodies;
    ObjectHandle *query_results;
    size_t query_count;
    size_t query_capacity;
    uint64_t query_stamp;
    size_t signal_bodies;
    size_t one_way_bodies;
    bool automatic;
};

typedef struct {
    b2Capsule capsule;
    b2Filter filter;
    b2BodyId support;
    ObjectHandle support_handle;
    b2Vec2 support_anchor;
    b2Pos support_position;
    bool has_shape;
} Character;

struct PhysicsBody {
    PhysicsWorld *world;
    PhysicsBody *previous;
    PhysicsBody *next;
    b2BodyId id;
    ObjectHandle handle;
    ObjectHandle contact_signals[2];
    b2Vec2 one_way;
    uint64_t query_stamp;
    double mass_override;
    PhysicsBodyKind kind;
    Character *character;
};

struct PhysicsJoint {
    PhysicsWorld *world;
    b2JointId id;
    PhysicsJointKind kind;
};

static const char *const closed_world = "physics world has been freed";
static const double radians_per_degree = 3.14159265358979323846 / 180;
static const double shape_slop = 0.005;

static bool bounded_vector(Vec2 value)
{
    return fabs(value.x) <= 1e9 && fabs(value.y) <= 1e9;
}

static b2Vec2 scaled_vector(const PhysicsWorld *world, Vec2 value)
{
    return (b2Vec2){(float)(value.x / world->pixels_per_meter), (float)(value.y / world->pixels_per_meter)};
}

static b2Pos world_point(const PhysicsWorld *world, Vec2 value)
{
#ifdef BOX2D_DOUBLE_PRECISION
    return (b2Pos){value.x / world->pixels_per_meter, value.y / world->pixels_per_meter};
#else
    return scaled_vector(world, value);
#endif
}

static Vec2 logical_vector(const PhysicsWorld *world, b2Vec2 value)
{
    return (Vec2){value.x * world->pixels_per_meter, value.y * world->pixels_per_meter};
}

static Vec2 logical_point(const PhysicsWorld *world, b2Pos value)
{
    return (Vec2){value.x * world->pixels_per_meter, value.y * world->pixels_per_meter};
}

static b2Rot degree_rotation(double degrees)
{
    return b2MakeRot((float)(fmod(degrees, 360) * radians_per_degree));
}

static bool is_one_way(const PhysicsBody *body)
{
    return body->one_way.x != 0 || body->one_way.y != 0;
}

static PhysicsBody *body_for_shape(b2ShapeId shape)
{
    return b2Body_GetUserData(b2Shape_GetBody(shape));
}

static bool face_allows_collision(const PhysicsBody *platform, const PhysicsBody *other, b2Vec2 face)
{
    if (!is_one_way(platform)) {
        return true;
    }
    b2Vec2 normal = b2RotateVector(b2Body_GetRotation(platform->id), platform->one_way);
    b2Vec2 relative = b2Sub(b2Body_GetLinearVelocity(other->id), b2Body_GetLinearVelocity(platform->id));
    return b2Dot(normal, face) >= 0.5f && b2Dot(normal, relative) <= 0.05f;
}

static bool one_way_collision(b2ShapeId first, b2ShapeId second, b2Vec2 normal)
{
    const PhysicsBody *a = body_for_shape(first), *b = body_for_shape(second);
    return !a || !b || (face_allows_collision(a, b, normal) && face_allows_collision(b, a, b2Neg(normal)));
}

static void one_way_contact(b2ShapeId first, b2ShapeId second, b2Manifold *manifold, void *context)
{
    (void)context;
    if (manifold->pointCount && !one_way_collision(first, second, manifold->normal)) {
        manifold->pointCount = 0;
    }
}

static bool one_way_continuous(b2ShapeId first, b2ShapeId second, b2Pos point, b2Vec2 normal, void *context)
{
    (void)point;
    (void)context;
    return one_way_collision(first, second, normal);
}

static void update_one_way_callbacks(PhysicsWorld *world)
{
    if (!B2_IS_NULL(world->id)) {
        b2World_SetPreSolveCallback(world->id, world->one_way_bodies ? one_way_contact : NULL,
                                   world->one_way_bodies ? one_way_continuous : NULL, NULL);
    }
}

const char *physics_world_create(PhysicsSimulation *simulation, Vec2 gravity, double pixels_per_meter,
                                 bool automatic, PhysicsWorld **result)
{
    if (!bounded_vector(gravity) || !(pixels_per_meter >= 1 && pixels_per_meter <= 100000)) {
        return "invalid world gravity or pixels per meter";
    }
    PhysicsWorld *world = calloc(1, sizeof *world);
    if (!world) {
        return "out of memory creating physics world";
    }
    world->pixels_per_meter = pixels_per_meter;
    b2WorldDef definition = b2DefaultWorldDef();
    definition.gravity = scaled_vector(world, gravity);
    definition.workerCount = 1;
    world->id = b2CreateWorld(&definition);
    if (B2_IS_NULL(world->id)) {
        free(world);
        return "Box2D could not allocate another physics world";
    }
    world->simulation = simulation;
    world->automatic = automatic;
    world->references = 1;
    world->next = simulation->worlds;
    if (world->next) {
        world->next->previous = world;
    }
    simulation->worlds = world;
    *result = world;
    return NULL;
}

const char *physics_world_default(PhysicsSimulation *simulation, PhysicsWorld **result)
{
    if (!simulation->default_world) {
        const char *failure = physics_world_create(simulation, (Vec2){0, 980}, 100, true, &simulation->default_world);
        if (failure) {
            return failure;
        }
    }
    *result = simulation->default_world;
    return NULL;
}

static void release_world(PhysicsWorld *world)
{
    if (--world->references == 0) {
        free(world);
    }
}

void physics_world_destroy(PhysicsWorld *world)
{
    if (!world || B2_IS_NULL(world->id)) {
        return;
    }
    PhysicsSimulation *simulation = world->simulation;
    if (world->previous) {
        world->previous->next = world->next;
    } else {
        simulation->worlds = world->next;
    }
    if (world->next) {
        world->next->previous = world->previous;
    }
    if (simulation->default_world == world) {
        simulation->default_world = NULL;
    }
    b2DestroyWorld(world->id);
    world->id = b2_nullWorldId;
    free(world->query_results);
    world->query_results = NULL;
    release_world(world);
}

void physics_simulation_destroy(PhysicsSimulation *simulation)
{
    while (simulation->worlds) {
        physics_world_destroy(simulation->worlds);
    }
    free(simulation->contacts);
    *simulation = (PhysicsSimulation){0};
}

static bool queue_contact(PhysicsSimulation *simulation, const PhysicsBody *self, const PhysicsBody *other,
                            bool ending, bool sensor)
{
    ObjectHandle signal = self->contact_signals[ending];
    if (!signal.generation) {
        return true;
    }
    if (!reserve(&simulation->contacts, &simulation->contact_capacity, simulation->contact_count + 1,
                 sizeof *simulation->contacts)) {
        return false;
    }
    simulation->contacts[simulation->contact_count++] = (PhysicsContact){signal, other->handle, sensor};
    return true;
}

static bool queue_contact_pair(PhysicsSimulation *simulation, b2ShapeId first, b2ShapeId second, bool ending, bool sensor)
{
    if (!b2Shape_IsValid(first) || !b2Shape_IsValid(second)) {
        return true;
    }
    const PhysicsBody *a = body_for_shape(first);
    const PhysicsBody *b = body_for_shape(second);
    return !a || !b || (queue_contact(simulation, a, b, ending, sensor) && queue_contact(simulation, b, a, ending, sensor));
}

static bool capture_contacts(PhysicsWorld *world)
{
    PhysicsSimulation *simulation = world->simulation;
    b2ContactEvents contacts = b2World_GetContactEvents(world->id);
    b2SensorEvents sensors = b2World_GetSensorEvents(world->id);
    for (int i = 0; i < contacts.beginCount; ++i) {
        b2ContactBeginTouchEvent event = contacts.beginEvents[i];
        if (!queue_contact_pair(simulation, event.shapeIdA, event.shapeIdB, false, false)) {
            return false;
        }
    }
    for (int i = 0; i < contacts.endCount; ++i) {
        b2ContactEndTouchEvent event = contacts.endEvents[i];
        if (!queue_contact_pair(simulation, event.shapeIdA, event.shapeIdB, true, false)) {
            return false;
        }
    }
    for (int i = 0; i < sensors.beginCount; ++i) {
        b2SensorBeginTouchEvent event = sensors.beginEvents[i];
        if (!queue_contact_pair(simulation, event.sensorShapeId, event.visitorShapeId, false, true)) {
            return false;
        }
    }
    for (int i = 0; i < sensors.endCount; ++i) {
        b2SensorEndTouchEvent event = sensors.endEvents[i];
        if (!queue_contact_pair(simulation, event.sensorShapeId, event.visitorShapeId, true, true)) {
            return false;
        }
    }
    return true;
}

const char *physics_world_step(PhysicsWorld *world, double seconds)
{
    if (B2_IS_NULL(world->id)) {
        return closed_world;
    }
    if (!(seconds >= 1e-6 && seconds <= 0.25)) {
        return "physics step must be between 0.000001 and 0.25 seconds";
    }
    PhysicsMetrics *metrics = world->simulation->metrics;
    uint64_t begin = 0, end;
    bool timed = metrics && runtime_clock_thread_cpu(&begin);
    b2World_Step(world->id, (float)seconds, 4);
    if (metrics) {
        ++metrics->steps;
        if (timed && runtime_clock_thread_cpu(&end) && end >= begin) {
            metrics->cpu_ns += end - begin;
            ++metrics->timed_steps;
        }
    }
    size_t original = world->simulation->contact_count;
    if (world->signal_bodies && !capture_contacts(world)) {
        world->simulation->contact_count = original;
        return "out of memory collecting physics contacts";
    }
    return NULL;
}

const char *physics_auto_step(PhysicsSimulation *simulation, double seconds)
{
    for (PhysicsWorld *world = simulation->worlds; world; world = world->next) {
        if (world->automatic) {
            const char *failure = physics_world_step(world, seconds);
            if (failure) {
                return failure;
            }
        }
    }
    return NULL;
}

const char *physics_world_gravity(PhysicsWorld *world, Vec2 *gravity, bool set)
{
    if (B2_IS_NULL(world->id)) {
        return closed_world;
    }
    if (!set) {
        *gravity = logical_vector(world, b2World_GetGravity(world->id));
    } else if (bounded_vector(*gravity)) {
        b2World_SetGravity(world->id, scaled_vector(world, *gravity));
    } else {
        return "invalid gravity vector";
    }
    return NULL;
}

bool physics_world_info(const PhysicsWorld *world, PhysicsWorldInfo *info)
{
    if (B2_IS_NULL(world->id)) {
        return false;
    }
    b2Counters counters = b2World_GetCounters(world->id);
    *info = (PhysicsWorldInfo){.gravity = logical_vector(world, b2World_GetGravity(world->id)),
                              .pixels_per_meter = world->pixels_per_meter, .body_count = counters.bodyCount,
                              .automatic = world->automatic};
    return true;
}

const char *physics_body_create(PhysicsWorld *world, PhysicsBodyKind kind, const PhysicsBodyOptions *options,
                                PhysicsBody **result)
{
    static const b2BodyType types[] = {[PHYSICS_STATIC] = b2_staticBody, [PHYSICS_DYNAMIC] = b2_dynamicBody,
                                      [PHYSICS_KINEMATIC] = b2_kinematicBody, [PHYSICS_CHARACTER] = b2_kinematicBody};
    if (B2_IS_NULL(world->id)) {
        return closed_world;
    }
    if ((unsigned)kind >= PHYSICS_BODY_KIND_COUNT || !bounded_vector(options->position) ||
        !bounded_vector(options->velocity) || !isfinite(options->rotation)) {
        return "invalid physics body type or transform";
    }
    PhysicsBody *body = calloc(1, sizeof *body);
    if (!body) {
        return "out of memory creating physics body";
    }
    if (kind == PHYSICS_CHARACTER) {
        if (options->velocity.x != 0 || options->velocity.y != 0) {
            free(body);
            return "character motion uses physics.move_and_slide";
        }
        body->character = calloc(1, sizeof *body->character);
        if (!body->character) {
            free(body);
            return "out of memory creating character body";
        }
    }
    b2BodyDef definition = b2DefaultBodyDef();
    definition.type = types[kind];
    definition.position = world_point(world, options->position);
    definition.rotation = degree_rotation(options->rotation);
    definition.linearVelocity = scaled_vector(world, options->velocity);
    definition.motionLocks.angularZ = options->fixed_rotation || kind == PHYSICS_CHARACTER;
    definition.isBullet = options->continuous && kind == PHYSICS_DYNAMIC;
    definition.userData = body;
    body->id = b2CreateBody(world->id, &definition);
    if (B2_IS_NULL(body->id)) {
        free(body->character);
        free(body);
        return "Box2D could not allocate another physics body";
    }
    body->world = world;
    body->kind = kind;
    body->next = world->bodies;
    if (body->next) {
        body->next->previous = body;
    }
    world->bodies = body;
    ++world->references;
    *result = body;
    return NULL;
}

void physics_body_destroy(PhysicsBody *body)
{
    if (!body) {
        return;
    }
    if (!B2_IS_NULL(body->world->id)) {
        b2DestroyBody(body->id);
    }
    if (body->contact_signals[0].generation || body->contact_signals[1].generation) {
        --body->world->signal_bodies;
    }
    if (is_one_way(body) && --body->world->one_way_bodies == 0) {
        update_one_way_callbacks(body->world);
    }
    if (body->previous) {
        body->previous->next = body->next;
    } else {
        body->world->bodies = body->next;
    }
    if (body->next) {
        body->next->previous = body->previous;
    }
    release_world(body->world);
    free(body->character);
    free(body);
}

void physics_body_bind(PhysicsBody *body, ObjectHandle handle)
{
    body->handle = handle;
}

bool physics_body_is_live(const PhysicsBody *body)
{
    return !B2_IS_NULL(body->world->id);
}

PhysicsBodyKind physics_body_kind(const PhysicsBody *body)
{
    return body->kind;
}

static void set_body_transform(PhysicsBody *body, b2Pos position, b2Rot rotation)
{
    b2Body_SetTransform(body->id, position, rotation);
    if (body->kind != PHYSICS_STATIC) {
        b2Body_SetAwake(body->id, true);
    }
}

void physics_body_contact_signal(PhysicsBody *body, bool ending, ObjectHandle signal)
{
    if (!body->contact_signals[0].generation && !body->contact_signals[1].generation) {
        ++body->world->signal_bodies;
    }
    body->contact_signals[ending] = signal;
}

const char *physics_body_vector(PhysicsBody *body, PhysicsBodyProperty property, Vec2 *value, bool set)
{
    if (B2_IS_NULL(body->world->id)) {
        return closed_world;
    }
    if (set && !bounded_vector(*value)) {
        return "physics vector exceeds the supported range";
    }
    if (property == PHYSICS_POSITION) {
        if (set) {
            if (body->character) {
                body->character->support = b2_nullBodyId;
            }
            set_body_transform(body, world_point(body->world, *value), b2Body_GetRotation(body->id));
        } else {
            *value = logical_point(body->world, b2Body_GetPosition(body->id));
        }
    } else if (set) {
        if (body->character) {
            return "character motion uses physics.move_and_slide";
        }
        if (body->kind == PHYSICS_STATIC) {
            return "a static body cannot have a velocity";
        }
        b2Body_SetLinearVelocity(body->id, scaled_vector(body->world, *value));
    } else {
        *value = logical_vector(body->world, b2Body_GetLinearVelocity(body->id));
    }
    return NULL;
}

static void apply_mass_override(PhysicsBody *body)
{
    if (body->mass_override > 0) {
        b2MassData mass = b2Body_GetMassData(body->id);
        float previous = mass.mass;
        mass.mass = (float)body->mass_override;
        if (previous > 0) {
            mass.rotationalInertia *= mass.mass / previous;
        }
        b2Body_SetMassData(body->id, mass);
    }
}

const char *physics_body_scalar(PhysicsBody *body, PhysicsBodyProperty property, double *value, bool set)
{
    b2BodyId id = body->id;
    if (B2_IS_NULL(body->world->id)) {
        return closed_world;
    }
    if (set && !isfinite(*value)) {
        return "physics property requires a finite value";
    }
    switch (property) {
    case PHYSICS_ROTATION:
        if (set) {
            if (body->character) {
                body->character->support = b2_nullBodyId;
            }
            set_body_transform(body, b2Body_GetPosition(id), degree_rotation(*value));
        } else {
            *value = b2Rot_GetAngle(b2Body_GetRotation(id)) / radians_per_degree;
        }
        break;
    case PHYSICS_ANGULAR_VELOCITY:
        if (set) {
            if (body->character) {
                return "character rotation uses physics.set_rotation";
            }
            if (body->kind == PHYSICS_STATIC || fabs(*value) > 1e6) {
                return "invalid angular velocity or static body";
            }
            b2Body_SetAngularVelocity(id, (float)(*value * radians_per_degree));
        } else {
            *value = b2Body_GetAngularVelocity(id) / radians_per_degree;
        }
        break;
    case PHYSICS_MASS:
        if (set) {
            if (body->kind != PHYSICS_DYNAMIC || !(*value >= 1e-6 && *value <= 1e6)) {
                return "mass requires a dynamic body and a mass in 0.000001..1000000 kilograms";
            }
            body->mass_override = *value;
            apply_mass_override(body);
        } else {
            *value = b2Body_GetMass(id);
        }
        break;
    case PHYSICS_GRAVITY_SCALE:
        if (set) {
            if (fabs(*value) > 1000) {
                return "gravity scale exceeds the supported range";
            }
            b2Body_SetGravityScale(id, (float)*value);
        } else {
            *value = b2Body_GetGravityScale(id);
        }
        break;
    default: return "invalid body property";
    }
    return NULL;
}

const char *physics_body_apply(PhysicsBody *body, Vec2 amount, const Vec2 *point, bool impulse)
{
    if (B2_IS_NULL(body->world->id)) {
        return closed_world;
    }
    if (body->kind != PHYSICS_DYNAMIC || !bounded_vector(amount) || (point && !bounded_vector(*point))) {
        return "force and impulse require a dynamic body and finite vectors";
    }
    b2Vec2 vector = scaled_vector(body->world, amount);
    if (point) {
        b2Pos at = world_point(body->world, *point);
        if (impulse) {
            b2Body_ApplyLinearImpulse(body->id, vector, at, true);
        } else {
            b2Body_ApplyForce(body->id, vector, at, true);
        }
    } else if (impulse) {
        b2Body_ApplyLinearImpulseToCenter(body->id, vector, true);
    } else {
        b2Body_ApplyForceToCenter(body->id, vector, true);
    }
    return NULL;
}

static bool distinct(b2Vec2 first, b2Vec2 second)
{
    return hypot((double)first.x - second.x, (double)first.y - second.y) > shape_slop;
}

static const char *shape_pre_solve(PhysicsBody *body, bool enabled)
{
    int count = b2Body_GetShapeCount(body->id);
    b2ShapeId local[16];
    b2ShapeId *shapes = count <= (int)(sizeof local / sizeof local[0]) ? local :
                         malloc((size_t)count * sizeof *shapes);
    if (!shapes) {
        return "out of memory updating platform shapes";
    }
    int found = b2Body_GetShapes(body->id, shapes, count);
    for (int i = 0; i < found; ++i) {
        if (!b2Shape_IsSensor(shapes[i])) {
            b2Shape_EnablePreSolveEvents(shapes[i], enabled);
        }
    }
    if (shapes != local) {
        free(shapes);
    }
    return NULL;
}

const char *physics_body_one_way(PhysicsBody *body, Vec2 normal, bool enabled)
{
    if (B2_IS_NULL(body->world->id)) {
        return closed_world;
    }
    if (body->kind != PHYSICS_STATIC && body->kind != PHYSICS_KINEMATIC) {
        return "one-way platforms require a static or kinematic body";
    }
    double length = hypot(normal.x, normal.y);
    if (enabled && !(length > 0 && isfinite(length))) {
        return "one-way direction must be finite and nonzero";
    }
    bool prior = is_one_way(body);
    if (enabled != prior) {
        const char *failure = shape_pre_solve(body, enabled);
        if (failure) {
            return failure;
        }
        if (enabled) {
            if (++body->world->one_way_bodies == 1) {
                update_one_way_callbacks(body->world);
            }
        } else if (--body->world->one_way_bodies == 0) {
            update_one_way_callbacks(body->world);
        }
    }
    body->one_way = enabled ? (b2Vec2){(float)(normal.x / length), (float)(normal.y / length)} : b2Vec2_zero;
    b2Body_WakeTouching(body->id);
    return NULL;
}

static const char *add_chain(PhysicsBody *body, const PhysicsShapeOptions *options, const b2ShapeDef *shape)
{
    if (body->kind != PHYSICS_STATIC || options->sensor || options->count < (options->loop ? 3u : 2u) ||
        options->count > 4096) {
        return "chains require a static body and 2..4096 points, or at least 3 for a loop";
    }
    b2Vec2 *points = malloc(options->count * sizeof *points);
    if (!points) {
        return "out of memory creating chain";
    }
    const char *failure = NULL;
    for (size_t i = 0; i < options->count; ++i) {
        points[i] = scaled_vector(body->world, options->points[i]);
        if (!bounded_vector(options->points[i]) || (i && !distinct(points[i - 1], points[i]))) {
            failure = "chain points must be finite with separated neighbors";
            break;
        }
    }
    if (!failure && options->loop && !distinct(points[options->count - 1], points[0])) {
        failure = "a closed chain must not repeat its first point";
    }
    if (!failure) {
        b2ChainDef chain = b2DefaultChainDef();
        chain.points = points;
        chain.pointCount = (int)options->count;
        size_t last = options->count - 1;
        chain.ghost1 = b2Sub(points[0], b2Sub(points[1], points[0]));
        chain.ghost2 = b2Add(points[last], b2Sub(points[last], points[last - 1]));
        chain.materials = &shape->material;
        chain.materialCount = 1;
        chain.isLoop = options->loop;
        chain.filter = shape->filter;
        chain.enableSensorEvents = true;
        b2ChainId id = b2CreateChain(body->id, &chain);
        if (B2_IS_NULL(id)) {
            failure = "Box2D rejected the chain";
        } else if (is_one_way(body)) {
            failure = shape_pre_solve(body, true);
            if (failure) {
                b2DestroyChain(id);
            }
        }
    }
    free(points);
    return failure;
}

const char *physics_body_add_shape(PhysicsBody *body, const PhysicsShapeOptions *options)
{
    if (B2_IS_NULL(body->world->id)) {
        return closed_world;
    }
    if (!(options->density >= 0 && options->density <= 1e6 && options->friction >= 0 && options->friction <= 10 &&
          options->bounce >= 0 && options->bounce <= 1) || !options->layer) {
        return "invalid physics material or zero collision layer";
    }
    bool character_shape = body->character && !options->sensor;
    if (character_shape && (options->kind != PHYSICS_CAPSULE || body->character->has_shape)) {
        return "character requires exactly one solid capsule shape";
    }
    b2ShapeDef shape = b2DefaultShapeDef();
    shape.density = (float)options->density;
    shape.material.friction = (float)options->friction;
    shape.material.restitution = (float)options->bounce;
    shape.filter.categoryBits = options->layer;
    shape.filter.maskBits = options->mask;
    shape.isSensor = options->sensor;
    shape.enableSensorEvents = true;
    shape.enableContactEvents = true;
    shape.enablePreSolveEvents = is_one_way(body);
    if (options->kind == PHYSICS_CHAIN) {
        return add_chain(body, options, &shape);
    }

    if (!bounded_vector(options->center) || !bounded_vector(options->size) || !isfinite(options->angle) ||
        !(options->radius >= 0 && options->radius <= 1e9)) {
        return "invalid physics shape coordinates";
    }
    b2Vec2 first = scaled_vector(body->world, options->center);
    b2Vec2 second = scaled_vector(body->world, options->size);
    float radius = (float)(options->radius / body->world->pixels_per_meter);
    b2ShapeId id = b2_nullShapeId;
    switch (options->kind) {
    case PHYSICS_RECT: {
        if (second.x * 0.5 <= shape_slop || second.y * 0.5 <= shape_slop) {
            return "rectangle dimensions are too small";
        }
        b2Polygon polygon = b2MakeOffsetBox(second.x * 0.5f, second.y * 0.5f, first, degree_rotation(options->angle));
        id = b2CreatePolygonShape(body->id, &shape, &polygon);
        break;
    }
    case PHYSICS_CIRCLE: {
        if (radius <= shape_slop) {
            return "circle radius is too small";
        }
        b2Circle circle = {.center = first, .radius = radius};
        id = b2CreateCircleShape(body->id, &shape, &circle);
        break;
    }
    case PHYSICS_CAPSULE: {
        if (radius <= shape_slop || !distinct(first, second)) {
            return "capsule needs separated endpoints and a positive radius";
        }
        b2Capsule capsule = {.center1 = first, .center2 = second, .radius = radius};
        id = b2CreateCapsuleShape(body->id, &shape, &capsule);
        if (character_shape && !B2_IS_NULL(id)) {
            body->character->capsule = capsule;
            body->character->filter = shape.filter;
            body->character->has_shape = true;
        }
        break;
    }
    case PHYSICS_LINE: {
        if (!distinct(first, second)) {
            return "line endpoints must be separated";
        }
        b2Segment line = {.point1 = first, .point2 = second};
        id = b2CreateSegmentShape(body->id, &shape, &line);
        break;
    }
    case PHYSICS_POLYGON: {
        if (options->count < 3 || options->count > B2_MAX_POLYGON_VERTICES) {
            return "polygon requires three through eight vertices";
        }
        b2Vec2 points[B2_MAX_POLYGON_VERTICES];
        for (size_t i = 0; i < options->count; ++i) {
            if (!bounded_vector(options->points[i])) {
                return "invalid polygon vertex";
            }
            points[i] = scaled_vector(body->world, options->points[i]);
        }
        b2Hull hull = b2ComputeHull(points, (int)options->count);
        if (hull.count < 3 || (!options->simplify_hull && hull.count != (int)options->count)) {
            return "polygon vertices must form a separated convex hull";
        }
        b2Polygon polygon = b2MakePolygon(&hull, 0);
        id = b2CreatePolygonShape(body->id, &shape, &polygon);
        break;
    }
    case PHYSICS_CHAIN: break;
    }
    if (B2_IS_NULL(id)) {
        return "Box2D rejected the collision shape";
    }
    apply_mass_override(body);
    return NULL;
}

typedef struct {
    PhysicsWorld *world;
    const PhysicsQuery *query;
    PhysicsHit *hit;
    b2Pos origin;
    bool failed;
} QueryState;

static PhysicsBody *query_body(b2ShapeId shape, const PhysicsQuery *query)
{
    if (!query->sensors && b2Shape_IsSensor(shape)) {
        return NULL;
    }
    PhysicsBody *body = body_for_shape(shape);
    return body != query->ignore ? body : NULL;
}

static float cast_query_hit(b2ShapeId shape, b2Pos point, b2Vec2 normal, float fraction, void *context)
{
    QueryState *state = context;
    // Reject just this shape and keep the current search interval.
    if (fraction == 0 && state->query->ignore_initial) {
        return -1;
    }
    const PhysicsBody *body = query_body(shape, state->query);
    if (!body) {
        return -1;
    }
    PhysicsHit *hit = state->hit;
    if (!hit->body.generation || fraction < hit->fraction ||
        (fraction == hit->fraction && body->handle.index < hit->body.index)) {
        *hit = (PhysicsHit){.body = body->handle, .point = logical_point(state->world, point),
                            .normal = {normal.x, normal.y}, .fraction = fraction};
    }
    return (float)hit->fraction;
}

// Measure in a frame centered on the query. Subtract before converting to
// float so moving far along one axis cannot widen the pick on the other.
static bool point_distance(const QueryState *state, const PhysicsBody *body, b2ShapeId shape, PhysicsHit *hit)
{
    // Shape A is the query point at the origin.
    b2DistanceInput input = {.proxyA = {.count = 1}, .useRadii = true};
    b2ShapeType type = b2Shape_GetType(shape);
    switch (type) {
    case b2_circleShape: {
        b2Circle circle = b2Shape_GetCircle(shape);
        input.proxyB.points[0] = circle.center;
        input.proxyB.count = 1;
        input.proxyB.radius = circle.radius;
        break;
    }
    case b2_capsuleShape: {
        b2Capsule capsule = b2Shape_GetCapsule(shape);
        input.proxyB.points[0] = capsule.center1;
        input.proxyB.points[1] = capsule.center2;
        input.proxyB.count = 2;
        input.proxyB.radius = capsule.radius;
        break;
    }
    case b2_polygonShape: {
        b2Polygon polygon = b2Shape_GetPolygon(shape);
        input.proxyB = b2MakeProxy(polygon.vertices, polygon.count, polygon.radius);
        break;
    }
    case b2_segmentShape: case b2_chainSegmentShape: {
        // Edges can be approached but have no filled interior to pick.
        if (state->query->kind == PHYSICS_QUERY_POINT) return false;
        b2Segment line = type == b2_segmentShape ? b2Shape_GetSegment(shape) : b2Shape_GetChainSegment(shape).segment;
        input.proxyB.points[0] = line.point1;
        input.proxyB.points[1] = line.point2;
        input.proxyB.count = 2;
        break;
    }
    default: return false;
    }

    Vec2 point = state->query->position;
    double scale = state->world->pixels_per_meter;
    b2WorldTransform transform = b2Body_GetTransform(body->id);
    b2Vec2 relative = {
        transform.p.x == state->origin.x ? 0 : (float)(transform.p.x - point.x / scale),
        transform.p.y == state->origin.y ? 0 : (float)(transform.p.y - point.y / scale),
    };
    input.transform = (b2Transform){relative, transform.q};
    b2SimplexCache cache = {0};
    b2DistanceOutput result = b2ComputeShapeDistance(&input, &cache, NULL, 0);
    // Account for rounding at a boundary without using physics contact slop.
    double magnitude = fabs(relative.x * result.normal.x) + fabs(relative.y * result.normal.y);
    double epsilon = FLT_EPSILON * fmax(1, magnitude);
#ifndef BOX2D_DOUBLE_PRECISION
    // Project the uncertainty of the stored position onto the separation axis.
    epsilon += 0.5 * FLT_EPSILON * (fabs(transform.p.x * result.normal.x) + fabs(transform.p.y * result.normal.y));
#endif
    double distance = result.distance <= epsilon ? 0 : result.distance;
    if (distance > state->query->radius / scale + epsilon) return false;
    if (!hit) return true;
    if (distance > 0) {
        point.x += result.pointB.x * scale;
        point.y += result.pointB.y * scale;
    }
    *hit = (PhysicsHit){.body = body->handle, .point = point, .distance = distance * scale};
    return true;
}

static bool nearest_query_hit(b2ShapeId shape, void *context)
{
    QueryState *state = context;
    const PhysicsBody *body = query_body(shape, state->query);
    PhysicsHit *hit = state->hit;
    if (!body || (hit->body.generation && hit->distance == 0 && body->handle.index >= hit->body.index)) return true;

    PhysicsHit candidate;
    if (!point_distance(state, body, shape, &candidate)) return true;
    if (hit->body.generation) {
        if (candidate.distance > hit->distance) return true;
        if (candidate.distance == hit->distance) {
            // Break ties in overlap order, then by point on the same compound body.
            if (candidate.body.index > hit->body.index) return true;
            Vec2 p = candidate.point;
            if (candidate.body.index == hit->body.index &&
                (p.x > hit->point.x || (p.x == hit->point.x && p.y >= hit->point.y))) return true;
        }
    }
    *hit = candidate;
    return true;
}

static bool overlap_query_hit(b2ShapeId shape, void *context)
{
    QueryState *state = context;
    PhysicsWorld *world = state->world;
    PhysicsBody *body = query_body(shape, state->query);
    if (!body || body->query_stamp == world->query_stamp) return true;
    if (state->query->kind == PHYSICS_QUERY_POINT && !point_distance(state, body, shape, NULL)) return true;
    if (!reserve(&world->query_results, &world->query_capacity, world->query_count + 1, sizeof *world->query_results)) {
        state->failed = true;
        return false;
    }
    body->query_stamp = world->query_stamp;
    world->query_results[world->query_count++] = body->handle;
    return true;
}

static int compare_handles(const void *first, const void *second)
{
    uint32_t a = ((const ObjectHandle *)first)->index, b = ((const ObjectHandle *)second)->index;
    return (a > b) - (a < b);
}

const char *physics_query(PhysicsWorld *world, const PhysicsQuery *query, PhysicsHit *hit,
                          const ObjectHandle **bodies, size_t *count)
{
    if (B2_IS_NULL(world->id)) {
        return closed_world;
    }
    if (query->kind == PHYSICS_QUERY_NEAREST && !(query->radius > 0 && query->radius <= 1e9)) {
        return "radius must be positive and at most 1000000000";
    }
    if (!bounded_vector(query->position) || !bounded_vector(query->size) || !bounded_vector(query->motion) ||
        !(query->radius >= 0 && query->radius <= 1e9) || (query->ignore && query->ignore->world != world)) {
        return "invalid query coordinates or ignored body from a different world";
    }
    b2QueryFilter filter = b2DefaultQueryFilter();
    filter.categoryBits = UINT64_MAX;
    filter.maskBits = query->mask;
    QueryState state = {.world = world, .query = query, .hit = hit};
    *hit = (PhysicsHit){0};
    b2Pos origin = world_point(world, query->position);
    state.origin = origin;
    b2Vec2 motion = scaled_vector(world, query->motion);
    if (query->kind == PHYSICS_QUERY_RAY) {
        b2World_CastRay(world->id, origin, motion, filter, cast_query_hit, &state);
        return NULL;
    }
    b2Vec2 size = scaled_vector(world, query->size);
    float radius = (float)(query->radius / world->pixels_per_meter);
    if (query->kind == PHYSICS_QUERY_NEAREST) {
        b2AABB bounds = {{-radius, -radius}, {radius, radius}};
        b2World_OverlapAABB(world->id, origin, bounds, filter, nearest_query_hit, &state);
        hit->distance = fmin(query->radius, hit->distance);
        return NULL;
    }
    b2ShapeProxy proxy;
    if (query->kind != PHYSICS_QUERY_POINT) {
        if (query->kind == PHYSICS_QUERY_RECT ? (size.x <= 0 || size.y <= 0) : radius <= 0) {
            return "query shape dimensions must be positive";
        }
        b2Vec2 points[] = {{0, 0}, {size.x, size.y}};
        b2Vec2 corners[] = {{0, 0}, {size.x, 0}, size, {0, size.y}};
        proxy = query->kind == PHYSICS_QUERY_RECT ? b2MakeProxy(corners, 4, 0) :
                b2MakeProxy(points, query->kind == PHYSICS_QUERY_CIRCLE ? 1 : 2, radius);
        if (!query->overlap) {
            b2World_CastShape(world->id, origin, &proxy, motion, filter, cast_query_hit, &state);
            return NULL;
        }
    }
    world->query_count = 0;
    if (++world->query_stamp == 0) {
        for (PhysicsBody *body = world->bodies; body; body = body->next) {
            body->query_stamp = 0;
        }
        world->query_stamp = 1;
    }
    if (query->kind == PHYSICS_QUERY_POINT) {
        b2World_OverlapAABB(world->id, origin, (b2AABB){0}, filter, overlap_query_hit, &state);
    } else {
        b2World_OverlapShape(world->id, origin, &proxy, filter, overlap_query_hit, &state);
    }
    if (state.failed) {
        return "out of memory collecting physics overlaps";
    }
    if (world->query_count > 1) {
        qsort(world->query_results, world->query_count, sizeof *world->query_results, compare_handles);
    }
    *bodies = world->query_results;
    *count = world->query_count;
    return NULL;
}

enum { DEBUG_OUTLINE_POINTS = DRAW_MAX_CIRCLE_SEGMENTS + 2 };

typedef struct {
    PhysicsWorld *world;
    Graphics *graphics;
    const uint32_t *color;
    const char *failure;
} PhysicsDebug;

static uint32_t debug_color(const PhysicsDebug *debug, b2HexColor color, bool fill)
{
    uint32_t rgba = debug->color ? *debug->color : (uint32_t)color << 8 | 255;
    return fill ? (rgba & ~UINT32_C(255)) | ((rgba & 255) * 96 / 255) : rgba;
}

static void debug_outline(PhysicsDebug *debug, const Vec2 *points, size_t count, b2HexColor color, bool fill)
{
    if (fill && !debug->failure) {
        Vec2 triangles[3 * (DEBUG_OUTLINE_POINTS - 2)];
        size_t used = 0;
        for (size_t i = 2; i < count; ++i) {
            triangles[used++] = points[0];
            triangles[used++] = points[i - 1];
            triangles[used++] = points[i];
        }
        debug->failure = graphics_triangles(debug->graphics, triangles, used, debug_color(debug, color, true));
    }
    for (size_t i = 0; i < count && !debug->failure; ++i) {
        debug->failure = draw_line(debug->graphics, points[i], points[(i + 1) % count], 1, debug_color(debug, color, false));
    }
}

static Vec2 debug_transform(const PhysicsWorld *world, b2WorldTransform transform, b2Vec2 vertex)
{
    Vec2 origin = logical_point(world, transform.p);
    Vec2 offset = logical_vector(world, b2RotateVector(transform.q, vertex));
    return (Vec2){origin.x + offset.x, origin.y + offset.y};
}

static void debug_polygon(PhysicsDebug *debug, b2WorldTransform transform, const b2Vec2 *vertices, int count,
                          b2HexColor color, bool fill)
{
    if (debug->failure || count < 2 || count > B2_MAX_POLYGON_VERTICES) {
        return;
    }
    Vec2 points[B2_MAX_POLYGON_VERTICES];
    for (int i = 0; i < count; ++i) {
        points[i] = debug_transform(debug->world, transform, vertices[i]);
    }
    debug_outline(debug, points, (size_t)count, color, fill);
}

static void debug_polygon_outline(b2WorldTransform transform, const b2Vec2 *vertices, int count,
                                   b2HexColor color, void *context)
{
    debug_polygon(context, transform, vertices, count, color, false);
}

static void debug_polygon_fill(b2WorldTransform transform, const b2Vec2 *vertices, int count, float radius,
                                b2HexColor color, void *context)
{
    (void)radius;
    debug_polygon(context, transform, vertices, count, color, true);
}

static void debug_circle(PhysicsDebug *debug, Vec2 center, double radius, b2HexColor color, bool fill)
{
    if (fill && !debug->failure) {
        debug->failure = draw_circle(debug->graphics, center, radius, true, 1, debug_color(debug, color, true));
    }
    if (!debug->failure) {
        debug->failure = draw_circle(debug->graphics, center, radius, false, 1, debug_color(debug, color, false));
    }
}

static void debug_circle_outline(b2Pos center, float radius, b2HexColor color, void *context)
{
    PhysicsDebug *debug = context;
    debug_circle(debug, logical_point(debug->world, center), radius * debug->world->pixels_per_meter, color, false);
}

static void debug_circle_fill(b2WorldTransform transform, b2Vec2 center, float radius, b2HexColor color, void *context)
{
    PhysicsDebug *debug = context;
    debug_circle(debug, debug_transform(debug->world, transform, center), radius * debug->world->pixels_per_meter, color, true);
}

static void debug_capsule(b2Pos first, b2Pos second, float radius, b2HexColor color, void *context)
{
    PhysicsDebug *debug = context;
    if (debug->failure) {
        return;
    }
    Vec2 a = logical_point(debug->world, first), b = logical_point(debug->world, second);
    double angle = atan2(b.y - a.y, b.x - a.x) - 90 * radians_per_degree;
    double r = radius * debug->world->pixels_per_meter;
    unsigned full = draw_circle_segments(r * graphics_shape_scale(debug->graphics));
    size_t segments = full < 24 ? 12 : (full + 1) / 2;
    Vec2 points[DEBUG_OUTLINE_POINTS];
    for (size_t i = 0; i <= segments; ++i) {
        double turn = angle + (double)i * 180 * radians_per_degree / (double)segments;
        Vec2 direction = {cos(turn) * r, sin(turn) * r};
        points[i] = (Vec2){b.x + direction.x, b.y + direction.y};
        points[i + segments + 1] = (Vec2){a.x - direction.x, a.y - direction.y};
    }
    debug_outline(debug, points, 2 * (segments + 1), color, true);
}

static void debug_line(b2Pos first, b2Pos second, b2HexColor color, void *context)
{
    PhysicsDebug *debug = context;
    if (!debug->failure) {
        debug->failure = draw_line(debug->graphics, logical_point(debug->world, first), logical_point(debug->world, second),
                                   1, debug_color(debug, color, false));
    }
}

static void debug_point(b2Pos point, float size, b2HexColor color, void *context)
{
    PhysicsDebug *debug = context;
    if (!debug->failure) {
        debug->failure = draw_circle(debug->graphics, logical_point(debug->world, point), fmax(0.5, size * 0.5), true, 1,
                                     debug_color(debug, color, false));
    }
}

static void debug_bounds(b2AABB bounds, b2HexColor color, void *context)
{
    PhysicsDebug *debug = context;
    if (!debug->failure) {
        Vec2 first = logical_vector(debug->world, bounds.lowerBound), second = logical_vector(debug->world, bounds.upperBound);
        Rect rect = {first.x, first.y, second.x - first.x, second.y - first.y};
        debug->failure = draw_rect(debug->graphics, rect, false, 1, debug_color(debug, color, false));
    }
}

const char *physics_debug_draw(PhysicsWorld *world, Graphics *graphics, const uint32_t *color, bool contacts, bool bounds)
{
    if (B2_IS_NULL(world->id)) {
        return closed_world;
    }
    Vec2 dimensions;
    if (!graphics_target_size(graphics, &dimensions)) {
        return "no drawing target is active";
    }
    PhysicsDebug debug = {.world = world, .graphics = graphics, .color = color};
    b2DebugDraw draw = b2DefaultDebugDraw();
    draw.DrawPolygonFcn = debug_polygon_outline;
    draw.DrawSolidPolygonFcn = debug_polygon_fill;
    draw.DrawCircleFcn = debug_circle_outline;
    draw.DrawSolidCircleFcn = debug_circle_fill;
    draw.DrawSolidCapsuleFcn = debug_capsule;
    draw.DrawLineFcn = debug_line;
    draw.DrawPointFcn = debug_point;
    draw.DrawBoundsFcn = debug_bounds;
    draw.drawContacts = contacts;
    draw.drawBounds = bounds;
    draw.drawJoints = true;
    draw.context = &debug;
    b2World_Draw(world->id, &draw);
    return debug.failure;
}

static const char *joint_state(const PhysicsJoint *joint)
{
    if (B2_IS_NULL(joint->world->id)) {
        return closed_world;
    }
    return b2Joint_IsValid(joint->id) ? NULL : "physics joint lost an attached body";
}

static b2Transform joint_frame(b2BodyId body, b2Pos anchor, b2Rot direction)
{
    return (b2Transform){b2Body_GetLocalPoint(body, anchor), b2InvMulRot(b2Body_GetRotation(body), direction)};
}

const char *physics_joint_create(PhysicsJointKind kind, PhysicsBody *first, PhysicsBody *second,
                                 const PhysicsJointOptions *options, PhysicsJoint **result)
{
    PhysicsWorld *world = first->world;
    if (B2_IS_NULL(world->id) || B2_IS_NULL(second->world->id)) {
        return closed_world;
    }
    if (world != second->world || first == second) {
        return "joint requires two different bodies in the same world";
    }
    if (first->kind != PHYSICS_DYNAMIC && second->kind != PHYSICS_DYNAMIC) {
        return "joint requires at least one dynamic body";
    }
    if ((unsigned)kind >= PHYSICS_JOINT_KIND_COUNT ||
        !(options->length >= 0 && options->length <= 1e9 && options->frequency >= 0 && options->frequency <= 100 &&
          options->damping >= 0 && options->damping <= 10 && fabs(options->motor_speed) <= 1e9 &&
          options->motor_effort >= 0 && options->motor_effort <= 1e9) ||
        (options->anchor && !bounded_vector(*options->anchor)) ||
        (options->second_anchor && !bounded_vector(*options->second_anchor)) ||
        (options->limits && (!bounded_vector(*options->limits) || options->limits->x > options->limits->y))) {
        return "invalid joint anchors, limits, or motion settings";
    }
    if ((kind != PHYSICS_DISTANCE && options->length != 0) ||
        (kind == PHYSICS_WELD && (options->limits || options->motor_effort != 0 || options->motor_speed != 0))) {
        return "joint kind does not support those options";
    }
    bool limited = options->limits != NULL;
    Vec2 limits = limited ? *options->limits : (Vec2){0};
    if (limited && ((kind == PHYSICS_DISTANCE && limits.x < shape_slop * world->pixels_per_meter) ||
                    (kind == PHYSICS_HINGE && (limits.x < -178 || limits.y > 178)))) {
        return "joint limits are outside the supported range";
    }
    b2Rot direction = b2Rot_identity;
    if (kind == PHYSICS_SLIDER) {
        double length = hypot(options->axis.x, options->axis.y);
        if (!isfinite(length) || length <= 1e-9) {
            return "slider requires a nonzero axis";
        }
        direction = (b2Rot){(float)(options->axis.x / length), (float)(options->axis.y / length)};
    }
    b2Pos a = options->anchor ? world_point(world, *options->anchor) :
              b2Body_GetPosition(kind == PHYSICS_DISTANCE ? first->id : second->id);
    b2Pos b = options->second_anchor ? world_point(world, *options->second_anchor) :
              kind == PHYSICS_DISTANCE ? b2Body_GetPosition(second->id) : a;
    double length = options->length > 0 ? options->length / world->pixels_per_meter :
                    hypot((double)b.x - a.x, (double)b.y - a.y);
    if (kind == PHYSICS_DISTANCE && length <= shape_slop) {
        return "distance joint rest length is too short";
    }
    PhysicsJoint *joint = calloc(1, sizeof *joint);
    if (!joint) {
        return "out of memory creating physics joint";
    }
    b2JointDef base = b2DefaultDistanceJointDef().base;
    base.bodyIdA = first->id;
    base.bodyIdB = second->id;
    base.collideConnected = options->collide;
    base.localFrameA = joint_frame(first->id, a, direction);
    base.localFrameB = joint_frame(second->id, b, direction);
    double scale = world->pixels_per_meter;
    float hertz = (float)options->frequency, damping = (float)options->damping;
    bool motor = options->motor_effort > 0;
    switch (kind) {
    case PHYSICS_DISTANCE: {
        b2DistanceJointDef definition = b2DefaultDistanceJointDef();
        definition.base = base;
        definition.length = (float)length;
        definition.hertz = hertz;
        definition.dampingRatio = damping;
        definition.enableSpring = hertz > 0 || limited || motor;
        definition.enableLimit = limited;
        if (limited) {
            definition.minLength = (float)(limits.x / scale);
            definition.maxLength = (float)(limits.y / scale);
        }
        definition.enableMotor = motor;
        definition.motorSpeed = (float)(options->motor_speed / scale);
        definition.maxMotorForce = (float)(options->motor_effort / scale);
        joint->id = b2CreateDistanceJoint(world->id, &definition);
        break;
    }
    case PHYSICS_HINGE: {
        b2RevoluteJointDef definition = b2DefaultRevoluteJointDef();
        definition.base = base;
        definition.enableSpring = hertz > 0;
        definition.hertz = hertz;
        definition.dampingRatio = damping;
        definition.enableLimit = limited;
        definition.lowerAngle = (float)(limits.x * radians_per_degree);
        definition.upperAngle = (float)(limits.y * radians_per_degree);
        definition.enableMotor = motor;
        definition.motorSpeed = (float)(options->motor_speed * radians_per_degree);
        definition.maxMotorTorque = (float)(options->motor_effort / (scale * scale));
        joint->id = b2CreateRevoluteJoint(world->id, &definition);
        break;
    }
    case PHYSICS_SLIDER: {
        b2PrismaticJointDef definition = b2DefaultPrismaticJointDef();
        definition.base = base;
        definition.enableSpring = hertz > 0;
        definition.hertz = hertz;
        definition.dampingRatio = damping;
        definition.enableLimit = limited;
        definition.lowerTranslation = (float)(limits.x / scale);
        definition.upperTranslation = (float)(limits.y / scale);
        definition.enableMotor = motor;
        definition.motorSpeed = (float)(options->motor_speed / scale);
        definition.maxMotorForce = (float)(options->motor_effort / scale);
        joint->id = b2CreatePrismaticJoint(world->id, &definition);
        break;
    }
    case PHYSICS_WELD: {
        b2WeldJointDef definition = b2DefaultWeldJointDef();
        definition.base = base;
        definition.linearHertz = definition.angularHertz = hertz;
        definition.linearDampingRatio = definition.angularDampingRatio = damping;
        joint->id = b2CreateWeldJoint(world->id, &definition);
        break;
    }
    case PHYSICS_JOINT_KIND_COUNT: break;
    }
    if (B2_IS_NULL(joint->id)) {
        free(joint);
        return "Box2D rejected the joint";
    }
    joint->world = world;
    joint->kind = kind;
    ++world->references;
    *result = joint;
    return NULL;
}

void physics_joint_destroy(PhysicsJoint *joint)
{
    if (joint) {
        if (!joint_state(joint)) {
            b2DestroyJoint(joint->id);
        }
        release_world(joint->world);
        free(joint);
    }
}

const char *physics_joint_force(PhysicsJoint *joint, Vec2 *force)
{
    const char *failure = joint_state(joint);
    if (!failure) {
        *force = logical_vector(joint->world, b2Joint_GetConstraintForce(joint->id));
    }
    return failure;
}

const char *physics_joint_torque(PhysicsJoint *joint, double *torque)
{
    const char *failure = joint_state(joint);
    if (!failure) {
        double scale = joint->world->pixels_per_meter;
        *torque = b2Joint_GetConstraintTorque(joint->id) * scale * scale;
    }
    return failure;
}

const char *physics_joint_length(PhysicsJoint *joint, double *length, bool set)
{
    const char *failure = joint_state(joint);
    if (failure) {
        return failure;
    }
    if (joint->kind != PHYSICS_DISTANCE) {
        return "joint length is only available for a distance joint";
    }
    double scale = joint->world->pixels_per_meter;
    if (set) {
        if (!(*length > shape_slop * scale && *length <= 1e9)) {
            return "distance joint rest length is outside the supported range";
        }
        b2DistanceJoint_SetRestLength(joint->id, (float)(*length / scale));
    } else {
        *length = b2DistanceJoint_GetCurrentLength(joint->id) * scale;
    }
    return NULL;
}

typedef struct {
    PhysicsBody *body;
    const PhysicsBody *ignored;
    b2Capsule capsule;
    b2ShapeProxy proxy;
    b2QueryFilter filter;
    b2Vec2 up;
    float slope;
    b2Vec2 motion;
    b2Vec2 hit_normal;
    const PhysicsBody *hit_body;
    float fraction;
    bool floors_only;
} CharacterCast;

typedef struct {
    CharacterCast *cast;
    b2CollisionPlane planes[64];
    const PhysicsBody *bodies[64];
    int count;
    bool overflow;
} CharacterPlanes;

static bool character_face(const CharacterCast *cast, const PhysicsBody *solid, b2Vec2 face)
{
    if (solid == cast->body || solid == cast->ignored) {
        return false;
    }
    if (!is_one_way(solid)) {
        return true;
    }
    b2Vec2 normal = b2RotateVector(b2Body_GetRotation(solid->id), solid->one_way);
    return b2Dot(normal, face) >= 0.5f && b2Dot(normal, cast->motion) <= 0.0001f;
}

static bool floor_normal(const CharacterCast *cast, b2Vec2 normal)
{
    return b2Dot(cast->up, normal) >= cast->slope;
}

static float character_cast_hit(b2ShapeId shape, b2Pos point, b2Vec2 normal, float fraction, void *context)
{
    (void)point;
    CharacterCast *cast = context;
    const PhysicsBody *solid = body_for_shape(shape);
    if (!solid || b2Shape_IsSensor(shape) || !character_face(cast, solid, normal) ||
        b2Dot(cast->motion, normal) >= -1e-7f || (cast->floors_only && !floor_normal(cast, normal))) {
        return -1;
    }
    if (!cast->hit_body || fraction < cast->fraction ||
        (fraction == cast->fraction && solid->handle.index < cast->hit_body->handle.index)) {
        cast->hit_body = solid;
        cast->hit_normal = normal;
        cast->fraction = fraction;
    }
    return cast->fraction;
}

static bool character_plane_hit(b2ShapeId shape, const b2PlaneResult *plane, void *context)
{
    CharacterPlanes *result = context;
    const PhysicsBody *solid = body_for_shape(shape);
    if (!plane->hit || !solid || b2Shape_IsSensor(shape) || !character_face(result->cast, solid, plane->plane.normal)) {
        return true;
    }
    if (result->count == (int)(sizeof result->planes / sizeof result->planes[0])) {
        result->overflow = true;
        return false;
    }
    result->bodies[result->count] = solid;
    result->planes[result->count++] = (b2CollisionPlane){.plane = plane->plane, .pushLimit = FLT_MAX, .clipVelocity = true};
    return true;
}

static void character_planes(CharacterCast *cast, b2Pos origin, CharacterPlanes *planes)
{
    planes->cast = cast;
    planes->count = 0;
    planes->overflow = false;
    b2World_CollideMover(cast->body->world->id, origin, &cast->capsule, cast->filter, character_plane_hit, planes);
}

static void cast_character(CharacterCast *cast, b2Pos origin, b2Vec2 motion)
{
    cast->motion = motion;
    cast->hit_body = NULL;
    cast->fraction = 1;
    b2World_CastShape(cast->body->world->id, origin, &cast->proxy, motion, cast->filter, character_cast_hit, cast);
}

static b2Vec2 slide_vector(b2Vec2 motion, b2Vec2 normal)
{
    return b2MulSub(motion, fminf(0, b2Dot(motion, normal)), normal);
}

static void classify_wall(const CharacterCast *cast, b2Vec2 normal, PhysicsMoveResult *result)
{
    if (b2Dot(cast->up, normal) <= -cast->slope) {
        result->on_ceiling = true;
    } else if (!floor_normal(cast, normal)) {
        result->on_wall = true;
    }
}

static b2Pos sweep_character(CharacterCast *cast, b2Pos origin, b2Vec2 motion, int slides, PhysicsMoveResult *result)
{
    for (int i = 0; i < slides && b2LengthSquared(motion) > 1e-12f; ++i) {
        cast_character(cast, origin, motion);
        if (!cast->hit_body) {
            return b2OffsetPos(origin, motion);
        }

        /* Leave a small gap to keep the next tangential cast outside the surface. */
        float fraction = fmaxf(0, cast->fraction - 0.001f / b2Length(motion));
        origin = b2OffsetPos(origin, b2MulSV(fraction, motion));
        classify_wall(cast, cast->hit_normal, result);
        motion = slide_vector(b2MulSV(1 - fraction, motion), cast->hit_normal);
    }
    return origin;
}

static const PhysicsBody *previous_support(Character *character)
{
    if (B2_IS_NULL(character->support) || !b2Body_IsValid(character->support)) {
        return NULL;
    }
    const PhysicsBody *body = b2Body_GetUserData(character->support);
    return body && object_handle_equal(body->handle, character->support_handle) ? body : NULL;
}

const char *physics_move_and_slide(PhysicsBody *body, const PhysicsMoveOptions *options, PhysicsMoveResult *result)
{
    if (B2_IS_NULL(body->world->id)) {
        return closed_world;
    }
    Character *character = body->character;
    if (!character || !character->has_shape) {
        return "move_and_slide requires a character with a solid capsule";
    }
    if (!bounded_vector(options->motion) || !bounded_vector(options->up) ||
        !(options->floor_angle > 0 && options->floor_angle < 90 && options->snap >= 0 && options->snap <= 10000) ||
        options->slides < 1 || options->slides > 16) {
        return "invalid character motion, floor angle, snap distance or slide count";
    }
    *result = (PhysicsMoveResult){0};
    PhysicsWorld *world = body->world;
    b2Rot rotation = b2Body_GetRotation(body->id);
    CharacterCast cast = {
        .body = body,
        .capsule = {b2RotateVector(rotation, character->capsule.center1), b2RotateVector(rotation, character->capsule.center2),
                    character->capsule.radius},
        .filter = {character->filter.categoryBits, character->filter.maskBits},
        .slope = (float)cos(options->floor_angle * radians_per_degree),
    };
    double length = hypot(options->up.x, options->up.y);
    if (length > 0) {
        cast.up = (b2Vec2){(float)(options->up.x / length), (float)(options->up.y / length)};
    }
    b2Vec2 centers[] = {cast.capsule.center1, cast.capsule.center2};
    cast.proxy = b2MakeProxy(centers, 2, cast.capsule.radius);
    b2Pos start = b2Body_GetPosition(body->id);
    b2Pos position = start;
    const PhysicsBody *riding = previous_support(character);
    if (riding && length > 0) {
        b2Pos support_now = b2Body_GetWorldPoint(riding->id, character->support_anchor);
        cast.ignored = riding;
        position = sweep_character(&cast, position, b2SubPos(support_now, character->support_position),
                                   options->slides, result);
        cast.ignored = NULL;
    }

    b2Vec2 motion = scaled_vector(world, options->motion);
    bool rising = b2Dot(motion, cast.up) > 0.0001f;
    CharacterPlanes planes;
    cast.motion = motion;
    character_planes(&cast, position, &planes);
    if (planes.overflow) {
        return "too many contact planes around the character";
    }
    if (planes.count) {
        b2Vec2 correction = b2SolvePlanes(b2Vec2_zero, planes.planes, planes.count).delta;
        position = b2OffsetPos(position, correction);
        for (int i = 0; i < planes.count; ++i) {
            b2Plane plane = planes.planes[i].plane;
            if (b2PlaneSeparation(plane, correction) <= 0.001f) {
                motion = slide_vector(motion, plane.normal);
                classify_wall(&cast, plane.normal, result);
            }
        }
    }
    position = sweep_character(&cast, position, motion, options->slides, result);
    const PhysicsBody *support = NULL;
    b2Vec2 support_normal = b2Vec2_zero;
    if (length > 0 && !rising) {
        cast.motion = b2Neg(cast.up);
        character_planes(&cast, position, &planes);
        if (planes.overflow) {
            return "too many contact planes around the character";
        }
        for (int i = 0; i < planes.count; ++i) {
            b2Vec2 face = planes.planes[i].plane.normal;
            if (floor_normal(&cast, face) && (!support || b2Dot(cast.up, face) > b2Dot(cast.up, support_normal))) {
                support = planes.bodies[i];
                support_normal = face;
            }
        }
        if (!support && options->snap > 0) {
            b2Vec2 snap = b2MulSV((float)(-options->snap / world->pixels_per_meter), cast.up);
            cast.floors_only = true;
            cast_character(&cast, position, snap);
            if (cast.hit_body) {
                support = cast.hit_body;
                support_normal = cast.hit_normal;
                float fraction = fmaxf(0, cast.fraction - 0.001f / b2Length(snap));
                position = b2OffsetPos(position, b2MulSV(fraction, snap));
            }
        }
    }
    character->support = support ? support->id : b2_nullBodyId;
    if (support) {
        character->support_handle = support->handle;
        character->support_anchor = b2Body_GetLocalPoint(support->id, position);
        character->support_position = position;
        result->floor = support->handle;
        result->floor_normal = (Vec2){support_normal.x, support_normal.y};
    }
    if (position.x != start.x || position.y != start.y) {
        set_body_transform(body, position, rotation);
    }
    result->position = logical_point(world, position);
    result->motion = logical_vector(world, b2SubPos(position, start));
    return NULL;
}
