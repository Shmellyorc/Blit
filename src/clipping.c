#include "clipping.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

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

static double distance_coverage(double distance, double feather)
{
    if (feather == 0) {
        return distance <= 0 ? 1 : 0;
    }
    double amount = fmax(0, fmin(1, 0.5 - distance / feather));
    return amount * amount * (3 - 2 * amount);
}

static double coverage(const ClipSpec *spec, ClipGeometry shape, Vec2 point)
{
    if (spec->kind == CLIP_IMAGE) {
        return image_mask(spec, shape, point);
    }
    double distance = spec->kind == CLIP_RECTANGLE ? rectangle_distance(spec->bounds, point) :
                      spec->kind == CLIP_CIRCLE ? hypot(point.x - spec->center.x, point.y - spec->center.y) - spec->radius :
                      polygon_distance(spec, point);
    return distance_coverage(distance, spec->feather);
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

static void fill_constant(uint8_t *mask, const uint8_t *prior, size_t start, size_t end, double amount)
{
    if (amount == 1) {
        // Full coverage preserves the parent, including partial alpha.
        if (prior) memcpy(mask + start, prior + start, end - start);
        else memset(mask + start, 255, end - start);
    } else if (!prior || amount == 0) {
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

static void sample_span(const ClipSpec *spec, ClipGeometry shape, Vec2 origin, Vec2 scale,
                        int row, int first, int last, uint8_t *out, const uint8_t *in, size_t offset)
{
    for (int column = first; column < last; ++column, offset += 4) {
        Vec2 point = {(column + 0.5 - origin.x) / scale.x, (row + 0.5 - origin.y) / scale.y};
        double amount = coverage(spec, shape, point);
        unsigned alpha = in ? in[offset + 3] : 255;
        if (spec->subtract) {
            amount = 1 - amount;
        }
        write_pixel(out + offset, (uint8_t)lround(alpha * amount));
    }
}

const char *clip_rasterize(const ClipSpec *spec, int width, int height, Vec2 origin, Vec2 scale,
                           Rect parent, const ClipMask *prior, ClipAlignment alignment,
                           ClipMask *mask, Rect *coverage_bounds)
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
    int x0 = (int)parent.x, y0 = (int)parent.y;
    int x1 = x0 + (int)parent.width, y1 = y0 + (int)parent.height;
    if (outside == 0) {
        if (x0 < left) x0 = left;
        if (x1 > right) x1 = right;
        if (y0 < top) y0 = top;
        if (y1 > bottom) y1 = bottom;
    }
    *mask = (ClipMask){0};
    if (x0 >= x1 || y0 >= y1) {
        *coverage_bounds = (Rect){0};
        return NULL;
    }
    *coverage_bounds = (Rect){x0, y0, x1 - x0, y1 - y0};
    // An intersection with a hard rectangle only tightens the scissor.
    // Check the extreme pixel centers in logical coordinates too, since
    // fractional transforms can round differently on the way back.
    if (spec->kind == CLIP_RECTANGLE && spec->feather == 0 && !spec->subtract &&
        (alignment != CLIP_EVEN_EDGES || ((left | top | right | bottom) & 1) == 0)) {
        Vec2 first = {(left + 0.5 - origin.x) / scale.x, (top + 0.5 - origin.y) / scale.y};
        Vec2 last = {(right - 0.5 - origin.x) / scale.x, (bottom - 0.5 - origin.y) / scale.y};
        if (rectangle_distance(extent, first) <= 0 && rectangle_distance(extent, last) <= 0) {
            return NULL;
        }
    }

    // Effects on D3D12 can expand the scissor by a pixel. Keep the extra
    // texels transparent, even when the clip is inverse or subtractive.
    int x = x0, y = y0, end_x = x1, end_y = y1;
    if (alignment == CLIP_EVEN_EDGES) {
        x &= ~1;
        y &= ~1;
        if (x1 < width) end_x += x1 & 1;
        if (y1 < height) end_y += y1 & 1;
    } else if (alignment == CLIP_WEBGPU_ROWS) {
        // SDL WebGPU otherwise allocates an extra buffer and copies each
        // row separately. A 256-byte RGBA row spans 64 pixels.
        int aligned = (x1 - x0 + 63) & ~63;
        if (aligned <= width) {
            if (x + aligned > width) x = width - aligned;
            end_x = x + aligned;
        }
    }
    int w = end_x - x, h = end_y - y;
    size_t stride = (size_t)w * 4;
    bool padded = w != x1 - x0 || h != y1 - y0;
    uint8_t *pixels = padded ? calloc((size_t)h, stride) : malloc((size_t)h * stride);
    if (!pixels) {
        return "out of memory composing clip mask";
    }
    *mask = (ClipMask){x, y, w, h, pixels};
    // Only the stack limits a new layer. A separate draw scissor can
    // change before the first draw, or between draws under the same clip.
    int first = left > x0 ? left : x0;
    int last = right < x1 ? right : x1;
    // In the solid interior of a rectangle, the result is either the
    // parent mask or a hole. Check opposite pixel centers with the same
    // transform as the edge samples to guard against rounding at ties.
    int solid_left = 0, solid_right = 0, solid_top = 0, solid_bottom = 0;
    if (spec->kind == CLIP_RECTANGLE && first < last) {
        double half = spec->feather / 2;
        Rect r = spec->bounds;
        solid_left = pixel_boundary(origin.x + (r.x + half) * scale.x, width);
        solid_right = pixel_boundary(origin.x + (r.x + r.width - half) * scale.x, width);
        solid_top = pixel_boundary(origin.y + (r.y + half) * scale.y, height);
        solid_bottom = pixel_boundary(origin.y + (r.y + r.height - half) * scale.y, height);
        if (solid_left < first) solid_left = first;
        if (solid_right > last) solid_right = last;
        Vec2 a = {(solid_left + 0.5 - origin.x) / scale.x, (solid_top + 0.5 - origin.y) / scale.y};
        Vec2 b = {(solid_right - 0.5 - origin.x) / scale.x, (solid_bottom - 0.5 - origin.y) / scale.y};
        if (solid_left >= solid_right ||
            distance_coverage(rectangle_distance(r, a), spec->feather) != 1 ||
            distance_coverage(rectangle_distance(r, b), spec->feather) != 1) {
            solid_bottom = solid_top;
        }
    }
    size_t row_bytes = (size_t)(x1 - x0) * 4;
    for (int row = y0; row < y1; ++row) {
        uint8_t *out = pixels + (size_t)(row - y) * stride + (size_t)(x0 - x) * 4;
        const uint8_t *in = prior ? prior->pixels +
            ((size_t)(row - prior->y) * (size_t)prior->width + (size_t)(x0 - prior->x)) * 4 : NULL;
        if (row < top || row >= bottom || first >= last) {
            fill_constant(out, in, 0, row_bytes, outside);
            continue;
        }
        size_t offset = (size_t)(first - x0) * 4;
        if (offset) fill_constant(out, in, 0, offset, outside);
        if (row >= solid_top && row < solid_bottom) {
            sample_span(spec, shape, origin, scale, row, first, solid_left, out, in, offset);
            size_t start = (size_t)(solid_left - x0) * 4;
            offset = (size_t)(solid_right - x0) * 4;
            fill_constant(out, in, start, offset, spec->subtract ? 0 : 1);
            sample_span(spec, shape, origin, scale, row, solid_right, last, out, in, offset);
        } else {
            sample_span(spec, shape, origin, scale, row, first, last, out, in, offset);
        }
        offset = (size_t)(last - x0) * 4;
        if (offset < row_bytes) fill_constant(out, in, offset, row_bytes, outside);
    }
    return NULL;
}
