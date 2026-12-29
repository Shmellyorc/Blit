#include "camera.h"

#include <float.h>
#include <math.h>

static const double pi = 3.14159265358979323846;

static bool valid_point(Vec2 point)
{
    return fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9;
}

void camera_init(Camera *camera)
{
    *camera = (Camera){.cosine = 1, .zoom = 1};
}

bool camera_set_position(Camera *camera, Vec2 position)
{
    if (!valid_point(position)) {
        return false;
    }
    camera->position = position;
    camera->target = position;
    return true;
}

bool camera_set_offset(Camera *camera, Vec2 offset)
{
    if (!valid_point(offset)) {
        return false;
    }
    camera->offset = offset;
    return true;
}

bool camera_set_rotation(Camera *camera, double degrees)
{
    if (!isfinite(degrees)) {
        return false;
    }
    camera->rotation = fmod(degrees, 360);
    if (fmod(camera->rotation, 90) == 0) {
        static const double cosines[] = {1, 0, -1, 0};
        static const double sines[] = {0, 1, 0, -1};
        unsigned quarter = (unsigned)((int)(camera->rotation / 90) + 4) % 4;
        camera->cosine = cosines[quarter];
        camera->sine = sines[quarter];
    } else {
        double angle = camera->rotation * (pi / 180);
        camera->cosine = cos(angle);
        camera->sine = sin(angle);
    }
    return true;
}

bool camera_set_zoom(Camera *camera, double zoom)
{
    if (!(zoom >= 1e-6 && zoom <= 1e6)) {
        return false;
    }
    camera->zoom = zoom;
    return true;
}

bool camera_set_smoothing(Camera *camera, double rate)
{
    if (!(rate >= 0 && rate <= 1e6)) {
        return false;
    }
    camera->smoothing = rate;
    if (rate == 0) {
        camera->position = camera->target;
    }
    return true;
}

const char *camera_set_bounds(Camera *camera, const Rect *bounds, const Vec2 *size)
{
    if (bounds && (!valid_point((Vec2){bounds->x, bounds->y}) || bounds->width < 0 || bounds->height < 0 ||
                   !valid_point((Vec2){bounds->x + bounds->width, bounds->y + bounds->height}))) {
        return "camera.set_bounds received a value outside the supported range";
    }
    if (size && !bounds) {
        return "camera.set_bounds requires a bounds rectangle when size is supplied";
    }
    if (size && (!(size->x > 0 && size->y > 0) || !valid_point(*size))) {
        return "camera.set_bounds size must have positive dimensions at most 1000000000";
    }
    camera->bounds_size = size ? *size : (Vec2){0};
    camera->bounded = bounds != NULL;
    if (bounds) {
        camera->bounds = *bounds;
    }
    return NULL;
}

// Keep the part of the projected offset inside the zone. Scale the rounding
// allowance by the two terms of this axis, including when they cancel.
static double zone_offset(double a, double b, double half, bool *outside)
{
    double delta = a + b;
    double tolerance = 8 * DBL_EPSILON * (fabs(a) + fabs(b));
    if (fabs(delta) > half + tolerance) {
        *outside = true;
        return copysign(half, delta);
    }
    return fabs(delta) <= tolerance ? 0 : delta;
}

const char *camera_follow(Camera *camera, Vec2 target, const Vec2 *deadzone)
{
    if (!valid_point(target)) {
        return "camera.follow received a value outside the supported range";
    }
    if (deadzone && (deadzone->x < 0 || deadzone->y < 0 || !valid_point(*deadzone))) {
        return "camera.follow deadzone dimensions must be between 0 and 1000000000";
    }
    if (deadzone && (deadzone->x > 0 || deadzone->y > 0)) {
        // Measure from the current focus so a reversal can cancel a pending pan.
        // Work in camera axes before shake, offset and pixel snapping.
        Vec2 focus = camera->position;
        double dx = target.x - focus.x, dy = target.y - focus.y;
        double c = camera->cosine, s = camera->sine, half = 0.5 / camera->zoom;
        bool outside = false;
        double x = zone_offset(c * dx, s * dy, deadzone->x * half, &outside);
        double y = zone_offset(c * dy, -s * dx, deadzone->y * half, &outside);
        target = outside ? (Vec2){target.x - (c * x - s * y), target.y - (s * x + c * y)} : focus;
        if (!valid_point(target)) {
            return "camera.follow deadzone moves the focus outside the supported range";
        }
    }
    camera->target = target;
    if (camera->smoothing == 0) {
        camera->position = target;
    }
    return NULL;
}

bool camera_shake(Camera *camera, double strength, double duration, double frequency)
{
    if (!(strength >= 0 && strength <= 1e6 && duration >= 0 && duration <= 1e6 &&
          frequency > 0 && frequency <= 1000)) {
        return false;
    }
    camera->shake_strength = strength;
    camera->shake_duration = duration;
    camera->shake_frequency = frequency;
    camera->shake_elapsed = 0;
    return true;
}

static double bound_axis(double center, double start, double length, double half_size)
{
    if (length < 2 * half_size) {
        return start + length * 0.5;
    }
    return fmin(fmax(center, start + half_size), start + length - half_size);
}

static Vec2 bounded_focus(const Camera *camera, Vec2 size, Vec2 focus)
{
    if (!camera->bounded || !(size.x > 0 && size.y > 0)) {
        return focus;
    }
    double cosine = fabs(camera->cosine), sine = fabs(camera->sine);
    double half_width = (cosine * size.x + sine * size.y) / (2 * camera->zoom);
    double half_height = (sine * size.x + cosine * size.y) / (2 * camera->zoom);
    return (Vec2){bound_axis(focus.x, camera->bounds.x, camera->bounds.width, half_width),
                  bound_axis(focus.y, camera->bounds.y, camera->bounds.height, half_height)};
}

bool camera_update(Camera *camera, double seconds, Vec2 size)
{
    if (!(seconds >= 0 && isfinite(seconds))) {
        return false;
    }
    // Automatic updates share a target. A split view may follow in a smaller pane.
    // Rendering still uses the size of each actual destination.
    if (camera->bounds_size.x > 0) {
        size = camera->bounds_size;
    }
    Vec2 focus = camera->smoothing > 0 ? camera->position : camera->target;
    camera->position = bounded_focus(camera, size, focus);
    if (seconds == 0) return true;
    if (camera->smoothing > 0) {
        Vec2 target = bounded_focus(camera, size, camera->target);
        double amount = -expm1(-camera->smoothing * seconds);
        camera->position.x += (target.x - camera->position.x) * amount;
        camera->position.y += (target.y - camera->position.y) * amount;
    }
    camera->shake_elapsed = fmin(camera->shake_elapsed + seconds, camera->shake_duration);
    return true;
}

static double snap_translation(double value)
{
    // Resolve half pixels toward the positive axis, even as the translation
    // crosses zero. Adding 0.5 first can round a value just below the tie up.
    double lower = floor(value);
    return value - lower < 0.5 ? lower : lower + 1;
}

bool camera_transform(const Camera *camera, Vec2 size, CameraTransform *transform)
{
    if (!(size.x > 0 && size.y > 0 && valid_point(size))) {
        return false;
    }
    if (!camera) {
        *transform = (CameraTransform){.cosine = 1, .zoom = 1};
        return true;
    }
    Vec2 position = camera->smoothing > 0 ? camera->position : camera->target;
    Vec2 focus = bounded_focus(camera, size, position);
    double cosine = camera->cosine, sine = camera->sine, zoom = camera->zoom;
    Vec2 translation = {size.x / 2 + camera->offset.x, size.y / 2 + camera->offset.y};
    if (camera->pixel_snap) {
        // Snapping applies to the translation of the world origin.
        translation.x -= zoom * (cosine * focus.x + sine * focus.y);
        translation.y -= zoom * (cosine * focus.y - sine * focus.x);
        focus = (Vec2){0, 0};
    }
    if (camera->shake_elapsed < camera->shake_duration) {
        double amplitude = camera->shake_strength * (1 - camera->shake_elapsed / camera->shake_duration);
        double phase = camera->shake_elapsed * camera->shake_frequency * (2 * pi);
        translation.x += sin(phase) * amplitude;
        translation.y += sin(phase * 1.371) * amplitude;
    }
    if (camera->pixel_snap) {
        translation.x = snap_translation(translation.x);
        translation.y = snap_translation(translation.y);
    }
    *transform = (CameraTransform){cosine, sine, zoom, translation, focus};
    return true;
}

Vec2 camera_world_to_screen(const CameraTransform *transform, Vec2 world)
{
    double c = transform->cosine, s = transform->sine, zoom = transform->zoom;
    world.x -= transform->focus.x;
    world.y -= transform->focus.y;
    return (Vec2){transform->translation.x + zoom * (c * world.x + s * world.y),
                  transform->translation.y + zoom * (c * world.y - s * world.x)};
}

Vec2 camera_screen_to_world(const CameraTransform *transform, Vec2 screen)
{
    double x = (screen.x - transform->translation.x) / transform->zoom;
    double y = (screen.y - transform->translation.y) / transform->zoom;
    double c = transform->cosine, s = transform->sine;
    return (Vec2){transform->focus.x + (c * x - s * y), transform->focus.y + (c * y + s * x)};
}

Rect camera_world_bounds(const CameraTransform *transform, Vec2 target_size)
{
    if (!transform) {
        return (Rect){0, 0, target_size.x, target_size.y};
    }
    Vec2 corners[] = {{0, 0}, {target_size.x, 0}, {0, target_size.y}, target_size};
    Vec2 minimum = camera_screen_to_world(transform, corners[0]);
    Vec2 maximum = minimum;
    for (size_t i = 1; i < sizeof corners / sizeof *corners; ++i) {
        Vec2 point = camera_screen_to_world(transform, corners[i]);
        minimum = (Vec2){fmin(minimum.x, point.x), fmin(minimum.y, point.y)};
        maximum = (Vec2){fmax(maximum.x, point.x), fmax(maximum.y, point.y)};
    }
    return (Rect){minimum.x, minimum.y, maximum.x - minimum.x, maximum.y - minimum.y};
}
