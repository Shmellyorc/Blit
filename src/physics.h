#ifndef BLIT_PHYSICS_H
#define BLIT_PHYSICS_H

#include "value.h"

typedef struct PhysicsWorld PhysicsWorld;
typedef struct PhysicsBody PhysicsBody;
typedef struct PhysicsJoint PhysicsJoint;
typedef struct Graphics Graphics;

typedef struct {
    ObjectHandle signal;
    ObjectHandle other;
    bool sensor;
} PhysicsContact;

typedef struct {
    PhysicsWorld *worlds;
    PhysicsWorld *default_world;
    PhysicsContact *contacts;
    size_t contact_count;
    size_t contact_capacity;
    struct PhysicsMetrics *metrics;
} PhysicsSimulation;

typedef struct PhysicsMetrics {
    uint64_t steps;
    uint64_t cpu_ns;
    uint64_t timed_steps;
} PhysicsMetrics;

typedef enum {
    PHYSICS_STATIC, PHYSICS_DYNAMIC, PHYSICS_KINEMATIC, PHYSICS_CHARACTER, PHYSICS_BODY_KIND_COUNT,
} PhysicsBodyKind;

typedef struct {
    Vec2 gravity;
    double pixels_per_meter;
    int body_count;
    bool automatic;
} PhysicsWorldInfo;

typedef enum {
    PHYSICS_RECT, PHYSICS_CIRCLE, PHYSICS_CAPSULE, PHYSICS_POLYGON, PHYSICS_LINE, PHYSICS_CHAIN,
} PhysicsShapeKind;

typedef enum {
    PHYSICS_POSITION, PHYSICS_VELOCITY, PHYSICS_ROTATION, PHYSICS_ANGULAR_VELOCITY,
    PHYSICS_MASS, PHYSICS_GRAVITY_SCALE,
} PhysicsBodyProperty;

typedef struct {
    Vec2 position;
    Vec2 velocity;
    double rotation;
    bool fixed_rotation;
    bool continuous;
} PhysicsBodyOptions;

typedef struct {
    PhysicsShapeKind kind;
    Vec2 center;
    Vec2 size;
    double angle;
    double radius;
    const Vec2 *points;
    size_t count;
    double density;
    double friction;
    double bounce;
    uint64_t layer;
    uint64_t mask;
    bool sensor;
    bool loop;
    bool simplify_hull;
} PhysicsShapeOptions;

typedef enum {
    PHYSICS_QUERY_RAY, PHYSICS_QUERY_RECT, PHYSICS_QUERY_CIRCLE, PHYSICS_QUERY_CAPSULE,
    PHYSICS_QUERY_POINT, PHYSICS_QUERY_NEAREST,
} PhysicsQueryKind;

typedef struct {
    PhysicsQueryKind kind;
    Vec2 position;
    Vec2 size;
    Vec2 motion;
    double radius;
    uint64_t mask;
    PhysicsBody *ignore;
    bool sensors;
    bool overlap;
    bool ignore_initial;
} PhysicsQuery;

typedef struct {
    ObjectHandle body;
    Vec2 point;
    Vec2 normal;
    double fraction;
    double distance;
} PhysicsHit;

typedef enum {
    PHYSICS_DISTANCE, PHYSICS_HINGE, PHYSICS_SLIDER, PHYSICS_WELD, PHYSICS_JOINT_KIND_COUNT,
} PhysicsJointKind;

typedef struct {
    const Vec2 *anchor;
    const Vec2 *second_anchor;
    const Vec2 *limits;
    Vec2 axis;
    double length;
    double frequency;
    double damping;
    double motor_speed;
    double motor_effort;
    bool collide;
} PhysicsJointOptions;

typedef struct {
    Vec2 motion;
    Vec2 up;
    double floor_angle;
    double snap;
    int slides;
} PhysicsMoveOptions;

typedef struct {
    Vec2 position;
    Vec2 motion;
    Vec2 floor_normal;
    ObjectHandle floor;
    bool on_wall;
    bool on_ceiling;
} PhysicsMoveResult;

const char *physics_world_create(PhysicsSimulation *simulation, Vec2 gravity, double pixels_per_meter,
                                 bool automatic, PhysicsWorld **result);
const char *physics_world_default(PhysicsSimulation *simulation, PhysicsWorld **result);
void physics_world_destroy(PhysicsWorld *world);
void physics_simulation_destroy(PhysicsSimulation *simulation);
const char *physics_auto_step(PhysicsSimulation *simulation, double seconds);
const char *physics_world_step(PhysicsWorld *world, double seconds);
const char *physics_world_gravity(PhysicsWorld *world, Vec2 *gravity, bool set);
bool physics_world_info(const PhysicsWorld *world, PhysicsWorldInfo *info);

const char *physics_body_create(PhysicsWorld *world, PhysicsBodyKind kind, const PhysicsBodyOptions *options,
                                PhysicsBody **result);
void physics_body_destroy(PhysicsBody *body);
void physics_body_bind(PhysicsBody *body, ObjectHandle handle);
bool physics_body_is_live(const PhysicsBody *body);
PhysicsBodyKind physics_body_kind(const PhysicsBody *body);
void physics_body_contact_signal(PhysicsBody *body, bool ending, ObjectHandle signal);
const char *physics_body_vector(PhysicsBody *body, PhysicsBodyProperty property, Vec2 *value, bool set);
const char *physics_body_scalar(PhysicsBody *body, PhysicsBodyProperty property, double *value, bool set);
const char *physics_body_apply(PhysicsBody *body, Vec2 amount, const Vec2 *point, bool impulse);
const char *physics_body_add_shape(PhysicsBody *body, const PhysicsShapeOptions *options);
const char *physics_body_one_way(PhysicsBody *body, Vec2 normal, bool enabled);
const char *physics_query(PhysicsWorld *world, const PhysicsQuery *query, PhysicsHit *hit,
                          const ObjectHandle **bodies, size_t *count);
const char *physics_debug_draw(PhysicsWorld *world, Graphics *graphics, const uint32_t *color, bool contacts, bool bounds);
const char *physics_joint_create(PhysicsJointKind kind, PhysicsBody *first, PhysicsBody *second,
                                 const PhysicsJointOptions *options, PhysicsJoint **result);
void physics_joint_destroy(PhysicsJoint *joint);
const char *physics_joint_force(PhysicsJoint *joint, Vec2 *force);
const char *physics_joint_torque(PhysicsJoint *joint, double *torque);
const char *physics_joint_length(PhysicsJoint *joint, double *length, bool set);
const char *physics_move_and_slide(PhysicsBody *body, const PhysicsMoveOptions *options, PhysicsMoveResult *result);

#endif
