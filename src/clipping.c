#include "clipping.h"

#include <math.h>
#include <stdlib.h>

typedef struct {
    Rect extent;
    double cosine;
    double sine;
} ClipGeometry;

bool mask_mode(Text text, MaskMode *mode)
{
    static const char *const names[] = {"alpha", "inverse", "stencil", "color"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        if (text_equal(text, text_from_cstr(names[i]))) {
            *mode = (MaskMode)i;
            return true;
        }
    }
    return false;
}

static bool valid_point(Vec2 point)
{
    return fabs(point.x) <= 1e9 && fabs(point.y) <= 1e9;
}

static void include_point(Rect *extent, Vec2 point)
{
    extent->x = fmin(extent->x, point.x);
    extent->y = fmin(extent->y, point.y);
    extent->width = fmax(extent->width, point.x);
    extent->height = fmax(extent->height, point.y);
}

static bool clip_extent(const ClipSpec *spec, ClipGeometry *shape)
{
    Rect extent;
    switch (spec->kind) {
    case CLIP_RECTANGLE:
        if (!(spec->bounds.width >= 0 && spec->bounds.height >= 0 &&
              valid_point((Vec2){spec->bounds.x, spec->bounds.y}) &&
              valid_point((Vec2){spec->bounds.x + spec->bounds.width, spec->bounds.y + spec->bounds.height}))) {
            return false;
        }
        extent = spec->bounds;
        break;
    case CLIP_CIRCLE:
        if (!(valid_point(spec->center) && spec->radius >= 0 && spec->radius <= 1e9)) {
            return false;
        }
        extent = (Rect){spec->center.x - spec->radius, spec->center.y - spec->radius,
                        spec->radius * 2, spec->radius * 2};
        break;
    case CLIP_POLYGON:
        if (spec->count < 3 || spec->count > 512) {
            return false;
        }
        extent = (Rect){INFINITY, INFINITY, -INFINITY, -INFINITY};
        for (size_t i = 0; i < spec->count; ++i) {
            if (!valid_point(spec->vertices[i])) {
                return false;
            }
            include_point(&extent, spec->vertices[i]);
        }
        extent.width -= extent.x;
        extent.height -= extent.y;
        break;
    case CLIP_IMAGE: {
        if (!spec->image.pixels || !valid_point(spec->center) || !valid_point(spec->scale) || spec->scale.x == 0 ||
            spec->scale.y == 0 || !isfinite(spec->rotation) || !(spec->opacity >= 0 && spec->opacity <= 1)) {
            return false;
        }
        double radians = fmod(spec->rotation, 360) * (3.14159265358979323846 / 180);
        shape->cosine = cos(radians);
        shape->sine = sin(radians);
        double width = spec->image.width * spec->scale.x, height = spec->image.height * spec->scale.y;
        Vec2 corners[] = {{0, 0}, {width, 0}, {width, height}, {0, height}};
        extent = (Rect){INFINITY, INFINITY, -INFINITY, -INFINITY};
        for (size_t i = 0; i < 4; ++i) {
            Vec2 point = {spec->center.x + corners[i].x * shape->cosine - corners[i].y * shape->sine,
                          spec->center.y + corners[i].x * shape->sine + corners[i].y * shape->cosine};
            if (!valid_point(point)) {
                return false;
            }
            include_point(&extent, point);
        }
        extent.width -= extent.x;
        extent.height -= extent.y;
        break;
    }
    default: return false;
    }
    double spread = spec->kind == CLIP_IMAGE ? 0 : spec->feather / 2;
    shape->extent = (Rect){extent.x - spread, extent.y - spread, extent.width + 2 * spread, extent.height + 2 * spread};
    return true;
}

static double segment_distance_squared(Vec2 p, Vec2 a, Vec2 b)
{
    double dx = b.x - a.x, dy = b.y - a.y;
    double length = dx * dx + dy * dy;
    if (length > 0) {
        double factor = fmax(0, fmin(1, ((p.x - a.x) * dx + (p.y - a.y) * dy) / length));
        a.x += factor * dx;
        a.y += factor * dy;
    }
    dx = p.x - a.x;
    dy = p.y - a.y;
    return dx * dx + dy * dy;
}

static double polygon_distance(const ClipSpec *spec, Vec2 p)
{
    bool inside = false;
    double nearest = INFINITY;
    Vec2 a = spec->vertices[spec->count - 1];
    for (size_t i = 0; i < spec->count; ++i) {
        Vec2 b = spec->vertices[i];
        if ((p.y < a.y) != (p.y < b.y) && p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) {
            inside = !inside;
        }
        if (spec->feather > 0) {
            nearest = fmin(nearest, segment_distance_squared(p, a, b));
        }
        a = b;
    }
    return inside ? -sqrt(nearest) : sqrt(nearest);
}

static double rectangle_distance(Rect rectangle, Vec2 point)
{
    double x = fmax(rectangle.x - point.x, point.x - rectangle.x - rectangle.width);
    double y = fmax(rectangle.y - point.y, point.y - rectangle.y - rectangle.height);
    if (x > 0 && y > 0) {
        return hypot(x, y);
    }
    return fmax(x, y);
}

static double pixel_mask(const ClipSpec *spec, int x, int y)
{
    ImageView image = spec->image;
    x = x < 0 ? 0 : x >= image.width ? image.width - 1 : x;
    y = y < 0 ? 0 : y >= image.height ? image.height - 1 : y;
    const uint8_t *pixel = image.pixels + (size_t)y * image.stride + (size_t)x * 4;
    if (spec->mode == MASK_COLOR) {
        uint32_t color = (uint32_t)pixel[0] << 24 | (uint32_t)pixel[1] << 16 | (uint32_t)pixel[2] << 8 | pixel[3];
        return color == spec->key ? 1 : 0;
    }
    return pixel[3] / 255.0;
}

static double image_mask(const ClipSpec *spec, ClipGeometry shape, Vec2 point)
{
    double dx = point.x - spec->center.x, dy = point.y - spec->center.y;
    double x = (dx * shape.cosine + dy * shape.sine) / spec->scale.x;
    double y = (dy * shape.cosine - dx * shape.sine) / spec->scale.y;
    double value = 0;
    if (x >= 0 && y >= 0 && x < spec->image.width && y < spec->image.height) {
        if (spec->linear && spec->mode != MASK_COLOR) {
            int left = (int)floor(x - 0.5), top = (int)floor(y - 0.5);
            double fx = x - 0.5 - left, fy = y - 0.5 - top;
            double a = (1 - fx) * pixel_mask(spec, left, top) + fx * pixel_mask(spec, left + 1, top);
            double b = (1 - fx) * pixel_mask(spec, left, top + 1) + fx * pixel_mask(spec, left + 1, top + 1);
            value = a * (1 - fy) + b * fy;
        } else {
            value = pixel_mask(spec, (int)x, (int)y);
        }
    }
    if (spec->mode == MASK_INVERSE) {
        value = 1 - value;
    } else if (spec->mode == MASK_STENCIL) {
        value = value >= 0.5 ? 1 : 0;
    }
    return value * spec->opacity;
}

static double coverage(const ClipSpec *spec, ClipGeometry shape, Vec2 point)
{
    Rect extent = shape.extent;
    if (point.x < extent.x || point.y < extent.y || point.x >= extent.x + extent.width ||
        point.y >= extent.y + extent.height) {
        return spec->kind == CLIP_IMAGE && spec->mode == MASK_INVERSE ? spec->opacity : 0;
    }
    if (spec->kind == CLIP_IMAGE) {
        return image_mask(spec, shape, point);
    }
    double distance = spec->kind == CLIP_RECTANGLE ? rectangle_distance(spec->bounds, point) :
                      spec->kind == CLIP_CIRCLE ? hypot(point.x - spec->center.x, point.y - spec->center.y) - spec->radius :
                      polygon_distance(spec, point);
    if (spec->feather == 0) {
        return distance <= 0 ? 1 : 0;
    }
    double amount = fmax(0, fmin(1, 0.5 - distance / spec->feather));
    return amount * amount * (3 - 2 * amount);
}

const char *clip_rasterize(const ClipSpec *spec, int width, int height, const uint8_t *prior, uint8_t **rgba)
{
    ClipGeometry shape = {0};
    if (!image_dimensions(width, height) || !(spec->feather >= 0 && spec->feather <= 1024) ||
        !clip_extent(spec, &shape)) {
        return "invalid clip geometry, mask transform, or target dimensions";
    }
    uint8_t *mask = malloc((size_t)width * (size_t)height * 4);
    if (!mask) {
        return "out of memory composing clip mask";
    }
    size_t offset = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x, offset += 4) {
            double amount = coverage(spec, shape, (Vec2){x + 0.5, y + 0.5});
            unsigned alpha = prior ? prior[offset + 3] : 255;
            if (spec->subtract) {
                amount = 1 - amount;
            }
            mask[offset] = mask[offset + 1] = mask[offset + 2] = 255;
            mask[offset + 3] = (uint8_t)lround(alpha * amount);
        }
    }
    *rgba = mask;
    return NULL;
}
