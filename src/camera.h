#ifndef BLIT_CAMERA_H
#define BLIT_CAMERA_H

#include "value.h"

typedef struct Camera {
    struct Camera *previous;
    struct Camera *next;
    Vec2 position;
    Vec2 target;
    Vec2 offset;
    Rect bounds;
    Vec2 bounds_size;
    double cosine, sine;
    double rotation;
    double zoom;
    double smoothing;
    double shake_strength;
    double shake_frequency;
    double shake_duration;
    double shake_elapsed;
    bool bounded;
    bool pixel_snap;
} Camera;

typedef struct {
    double cosine, sine;
    double zoom;
    Vec2 translation;
    Vec2 focus;
} CameraTransform;

void camera_init(Camera *camera);
bool camera_set_position(Camera *camera, Vec2 position);
bool camera_set_offset(Camera *camera, Vec2 offset);
bool camera_set_rotation(Camera *camera, double degrees);
bool camera_set_zoom(Camera *camera, double zoom);
bool camera_set_smoothing(Camera *camera, double rate);
const char *camera_set_bounds(Camera *camera, const Rect *bounds, const Vec2 *size);
const char *camera_follow(Camera *camera, Vec2 target, const Vec2 *deadzone);
bool camera_shake(Camera *camera, double strength, double duration, double frequency);
bool camera_update(Camera *camera, double seconds, Vec2 size);
bool camera_transform(const Camera *camera, Vec2 size, CameraTransform *transform);
Vec2 camera_world_to_screen(const CameraTransform *transform, Vec2 world);
Vec2 camera_screen_to_world(const CameraTransform *transform, Vec2 screen);
Rect camera_world_bounds(const CameraTransform *transform, Vec2 target_size);

#endif
