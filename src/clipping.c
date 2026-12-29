#include "clipping.h"

#include <math.h>
#include <stdlib.h>

typedef struct {
    Rect extent;
    double cosine;
    double sine;
} ClipGeometry;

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

static int pixel_boundary(double edge, int limit)
{
    // Coverage samples at x + 0.5 and uses a half-open extent.
    return (int)fmax(0, fmin(limit, ceil(edge - 0.5)));
}

static void write_pixel(uint8_t *pixel, uint8_t alpha)
{
    pixel[0] = pixel[1] = pixel[2] = 255;
    pixel[3] = alpha;
}

static void fill_outside(uint8_t *mask, const uint8_t *prior, size_t start, size_t end, double amount)
{
    if (!prior || amount == 0) {
        uint8_t alpha = (uint8_t)lround(255 * amount);
        for (size_t offset = start; offset < end; offset += 4) {
            write_pixel(mask + offset, alpha);
        }
    } else {
        for (size_t offset = start; offset < end; offset += 4) {
            write_pixel(mask + offset, (uint8_t)lround(prior[offset + 3] * amount));
        }
    }
}

const char *clip_rasterize(const ClipSpec *spec, int width, int height, Vec2 origin, Vec2 scale,
                           const uint8_t *prior, bool even_scissor, uint8_t **rgba, Rect *coverage_bounds)
{
    ClipGeometry shape = {0};
    if (!image_dimensions(width, height) || !(spec->feather >= 0 && spec->feather <= 1024) ||
        !clip_extent(spec, &shape)) {
        return "invalid clip geometry, mask transform, or target dimensions";
    }
    Rect extent = shape.extent;
    int left = pixel_boundary(origin.x + extent.x * scale.x, width);
    int right = pixel_boundary(origin.x + (extent.x + extent.width) * scale.x, width);
    int top = pixel_boundary(origin.y + extent.y * scale.y, height);
    int bottom = pixel_boundary(origin.y + (extent.y + extent.height) * scale.y, height);
    double outside = spec->kind == CLIP_IMAGE && spec->mode == MASK_INVERSE ? spec->opacity : 0;
    if (spec->subtract) {
        outside = 1 - outside;
    }
    *coverage_bounds = outside == 0 ? (Rect){left, top, right - left, bottom - top} :
                       (Rect){0, 0, width, height};
    // An intersection with a hard rectangle only tightens the scissor.
    // Check the extreme pixel centers in logical coordinates too, since
    // fractional transforms can round differently on the way back.
    if (spec->kind == CLIP_RECTANGLE && spec->feather == 0 && !spec->subtract &&
        (!even_scissor || ((left | top | right | bottom) & 1) == 0)) {
        Vec2 first = {(left + 0.5 - origin.x) / scale.x, (top + 0.5 - origin.y) / scale.y};
        Vec2 last = {(right - 0.5 - origin.x) / scale.x, (bottom - 0.5 - origin.y) / scale.y};
        if (left == right || top == bottom ||
            (rectangle_distance(extent, first) <= 0 && rectangle_distance(extent, last) <= 0)) {
            *rgba = NULL;
            return NULL;
        }
    }
    size_t stride = (size_t)width * 4;
    size_t bytes = stride * (size_t)height;
    uint8_t *mask = malloc(bytes);
    if (!mask) {
        return "out of memory composing clip mask";
    }
    fill_outside(mask, prior, 0, (size_t)top * stride, outside);
    for (int y = top; y < bottom; ++y) {
        size_t row = (size_t)y * stride;
        size_t offset = row + (size_t)left * 4;
        fill_outside(mask, prior, row, offset, outside);
        for (int x = left; x < right; ++x, offset += 4) {
            Vec2 point = {(x + 0.5 - origin.x) / scale.x, (y + 0.5 - origin.y) / scale.y};
            double amount = coverage(spec, shape, point);
            unsigned alpha = prior ? prior[offset + 3] : 255;
            if (spec->subtract) {
                amount = 1 - amount;
            }
            write_pixel(mask + offset, (uint8_t)lround(alpha * amount));
        }
        fill_outside(mask, prior, offset, row + stride, outside);
    }
    fill_outside(mask, prior, (size_t)bottom * stride, bytes, outside);
    *rgba = mask;
    return NULL;
}
