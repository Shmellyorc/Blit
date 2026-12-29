#include "noise.h"
#include "game_value.h"
#include "random_state.h"

#include <math.h>
#include <stdlib.h>

static uint64_t lattice(int64_t x, int64_t y, uint64_t seed)
{
    uint64_t a = (uint64_t)x * UINT64_C(0xd1b54a32d192ed03);
    uint64_t b = (uint64_t)y * UINT64_C(0x8cb92ba72f3d8dd7);
    return random_mix((a ^ b) + seed);
}

static double unit_fraction(uint64_t hash)
{
    return (double)(hash >> 11) * 0x1p-53;
}

static double gradient(uint64_t hash, double x, double y)
{
    const double diagonal = 0.7071067811865475244;
    switch (hash & 7) {
    case 0: return x;
    case 1: return -x;
    case 2: return y;
    case 3: return -y;
    case 4: return (x + y) * diagonal;
    case 5: return (x - y) * diagonal;
    case 6: return (y - x) * diagonal;
    default: return -(x + y) * diagonal;
    }
}

static double fade(double t)
{
    return t * t * t * (10.0 + t * (6.0 * t - 15.0));
}

static double interpolate(double first, double second, double amount)
{
    return fma(amount, second - first, first);
}

static double square_lattice(double x, double y, uint64_t seed, bool perlin)
{
    int64_t i = (int64_t)floor(x);
    int64_t j = (int64_t)floor(y);
    double fraction_x = x - (double)i, fraction_y = y - (double)j;
    double weight_x = fade(fraction_x), weight_y = fade(fraction_y);
    double row[2];
    for (int offset_y = 0; offset_y < 2; ++offset_y) {
        double near_y = fraction_y - offset_y;
        uint64_t left = lattice(i, j + offset_y, seed);
        uint64_t right = lattice(i + 1, j + offset_y, seed);
        double a = perlin ? gradient(left, fraction_x, near_y) : 2.0 * unit_fraction(left) - 1.0;
        double b = perlin ? gradient(right, fraction_x - 1.0, near_y) : 2.0 * unit_fraction(right) - 1.0;
        row[offset_y] = interpolate(a, b, weight_x);
    }
    return interpolate(row[0], row[1], weight_y);
}

static double simplex_corner(uint64_t hash, double x, double y)
{
    double weight = 0.5 - x * x - y * y;
    if (weight <= 0.0) {
        return 0.0;
    }
    weight *= weight;
    return weight * weight * gradient(hash, x, y);
}

static double simplex(double x, double y, uint64_t seed)
{
    const double skew = 0.3660254037844386468;
    const double unskew = 0.2113248654051871177;
    double offset = (x + y) * skew;
    double u = x + offset, v = y + offset;
    int64_t i = (int64_t)floor(u), j = (int64_t)floor(v);
    double fraction_u = u - (double)i, fraction_v = v - (double)j;
    double origin = (fraction_u + fraction_v) * unskew;
    double dx = fraction_u - origin, dy = fraction_v - origin;
    int step_x = dx > dy;
    int step_y = 1 - step_x;
    double first = simplex_corner(lattice(i, j, seed), dx, dy);
    double second = simplex_corner(lattice(i + step_x, j + step_y, seed),
                                   dx - step_x + unskew, dy - step_y + unskew);
    double third = simplex_corner(lattice(i + 1, j + 1, seed),
                                  dx - 1 + 2 * unskew, dy - 1 + 2 * unskew);
    return 70.0 * (first + second + third);
}

// Search the containing cell first. Even its farthest point is within
// sqrt(2), and cells two steps away cannot win at unit distance or less.
static const int cellular_offsets[] = {0, -1, 1, -2, 2};

static void cellular_bounds(double fraction, double bounds[5])
{
    // Distance to each cell interval in search order. Keep the same
    // subtraction order as the point calculation on the negative side.
    bounds[0] = 0;
    bounds[1] = (1 + fraction) - 1;
    bounds[2] = 1 - fraction;
    bounds[3] = (2 + fraction) - 1;
    bounds[4] = 2 - fraction;
}

static double cellular(double x, double y, uint64_t seed)
{
    int64_t i = (int64_t)floor(x), j = (int64_t)floor(y);
    double fraction_x = x - (double)i, fraction_y = y - (double)j;
    double nearest = 2.0;
    double low_x[5], low_y[5];
    cellular_bounds(fraction_x, low_x);
    cellular_bounds(fraction_y, low_y);
    for (int row = 0; row < 5; ++row) {
        if (row == 3 && nearest <= 1.0) {
            break;
        }
        double y_bound = low_y[row] * low_y[row];
        if (y_bound >= nearest) {
            continue;
        }
        int v = cellular_offsets[row];
        for (int column = 0; column < 5; ++column) {
            if (column == 3 && nearest <= 1.0) {
                break;
            }
            if (low_x[column] * low_x[column] + y_bound >= nearest) {
                continue;
            }
            int u = cellular_offsets[column];
            uint64_t hash = lattice(i + u, j + v, seed);
            double dx = u - fraction_x + unit_fraction(hash);
            double dy = v - fraction_y + unit_fraction(random_mix(hash ^ UINT64_C(0xe7037ed1a0b428db)));
            double distance = dx * dx + dy * dy;
            if (distance < nearest) {
                nearest = distance;
            }
        }
    }
    return sqrt(nearest * 0.5);
}

const char *noise_sample(NativeId kind, double x, double y, uint64_t seed, double *result)
{
    if (!isfinite(x) || !isfinite(y) || fabs(x) > 0x1p48 || fabs(y) > 0x1p48) {
        return "noise coordinates must be within [-2^48, 2^48]";
    }
    double sample;
    switch (kind) {
    case NATIVE_NOISE_PERLIN: case NATIVE_NOISE_VALUE:
        sample = square_lattice(x, y, seed, kind == NATIVE_NOISE_PERLIN);
        break;
    case NATIVE_NOISE_SIMPLEX: sample = simplex(x, y, seed); break;
    case NATIVE_NOISE_CELLULAR: sample = cellular(x, y, seed); break;
    default: return "unknown noise basis";
    }
    *result = sample < -1.0 ? -1.0 : sample > 1.0 ? 1.0 : sample;
    return NULL;
}

const char *noise_fractal(NativeId kind, double x, double y, uint64_t seed, int64_t octaves,
                          double lacunarity, double gain, double *result)
{
    if (octaves < 1 || octaves > 32 || !isfinite(lacunarity) || lacunarity < 1.0 ||
        !isfinite(gain) || gain < 0.0 || gain > 1.0) {
        return "fractal noise needs 1 to 32 octaves, lacunarity >= 1 and gain in [0, 1]";
    }
    double sum = 0.0, total = 0.0, weight = 1.0;
    for (int64_t octave = 0; octave < octaves && weight != 0.0; ++octave) {
        double sample;
        const char *failure = noise_sample(kind, x, y, seed, &sample);
        if (failure) {
            return failure;
        }
        sum = fma(weight, sample, sum);
        total += weight;
        weight *= gain;
        x *= lacunarity;
        y *= lacunarity;
    }
    *result = sum / total;
    return NULL;
}

static const char *texture_sample(const NoiseTexture *options, double x, double y, double *value)
{
    return noise_fractal(options->kind, x / options->scale.x, y / options->scale.y, options->seed,
                         options->octaves, options->lacunarity, options->gain, value);
}

static double wrap_pixel(double coordinate, int size)
{
    double wrapped = fmod(coordinate, size);
    return wrapped < 0 ? wrapped + size : wrapped;
}

/* Blend translated fields with flat slopes at both ends of each period.
   This also wraps simplex noise and nonintegral octave frequencies. */
static const char *tile_sample(const NoiseTexture *options, double x, double y, int width, int height, double *value)
{
    double a, b, c, d;
    const char *failure = texture_sample(options, x, y, &a);
    if (!failure) failure = texture_sample(options, x - width, y, &b);
    if (!failure) failure = texture_sample(options, x, y - height, &c);
    if (!failure) failure = texture_sample(options, x - width, y - height, &d);
    if (failure) return failure;
    double u = fade(x / width);
    *value = interpolate(interpolate(a, b, u), interpolate(c, d, u), fade(y / height));
    return NULL;
}

static const char *texture_offset(int width, int height, const NoiseTexture *options, Vec2 *result)
{
    if (!image_dimensions(width, height)) {
        return "image dimensions exceed the supported range";
    }
    Vec2 scale = options->scale;
    Vec2 offset = options->offset;
    if (!isfinite(scale.x) || !isfinite(scale.y) || scale.x <= 0 || scale.y <= 0) {
        return "scale components must be finite and positive";
    }
    if (!isfinite(offset.x) || !isfinite(offset.y)) {
        return "offset components must be finite";
    }
    if (options->seamless) {
        offset.x = wrap_pixel(offset.x, width);
        offset.y = wrap_pixel(offset.y, height);
    }
    *result = offset;
    return NULL;
}

static double wrap_position(double position, int size)
{
    if (position >= 0 && position < size) {
        return position;
    }
    double wrapped = wrap_pixel(position, size);
    // A tiny negative remainder plus size can round up to the endpoint.
    return wrapped == size ? 0 : wrapped;
}

static double texture_coordinate(double position, double offset, int size, bool seamless)
{
    double coordinate = position + offset;
    return seamless && coordinate >= size ? coordinate - size : coordinate;
}

static const char *pixel_weight(const NoiseTexture *options, double x, double y, int width, int height, double *weight)
{
    double value;
    const char *failure = options->seamless ? tile_sample(options, x, y, width, height, &value)
                                            : texture_sample(options, x, y, &value);
    if (!failure) {
        // Interpolation can overshoot by a rounding error near a seam.
        double normalized = options->kind == NATIVE_NOISE_CELLULAR ? value : (value + 1) * 0.5;
        *weight = normalized < 0 ? 0 : normalized > 1 ? 1 : normalized;
    }
    return failure;
}

const char *noise_texture_weight(Vec2 position, int width, int height, const NoiseTexture *options, double *result)
{
    Vec2 offset;
    const char *failure = texture_offset(width, height, options, &offset);
    if (failure) {
        return failure;
    }
    if (!isfinite(position.x) || !isfinite(position.y)) {
        return "position components must be finite";
    }
    if (options->seamless) {
        position.x = wrap_position(position.x, width);
        position.y = wrap_position(position.y, height);
    } else if (position.x < 0 || position.x >= width || position.y < 0 || position.y >= height) {
        return "position must be inside the texture when seamless is false";
    }
    double x = texture_coordinate(position.x, offset.x, width, options->seamless);
    double y = texture_coordinate(position.y, offset.y, height, options->seamless);
    return pixel_weight(options, x, y, width, height, result);
}

const char *noise_texture(int width, int height, const NoiseTexture *options, Image **result)
{
    Vec2 offset;
    const char *failure = texture_offset(width, height, options, &offset);
    if (failure) {
        return failure;
    }
    uint8_t *pixels = malloc((size_t)width * (size_t)height * 4);
    if (!pixels) return "out of memory allocating image pixels";
    uint8_t *out = pixels;
    for (int row = 0; row < height; ++row) {
        double y = texture_coordinate(row, offset.y, height, options->seamless);
        for (int column = 0; column < width; ++column) {
            double x = texture_coordinate(column, offset.x, width, options->seamless);
            double weight;
            failure = pixel_weight(options, x, y, width, height, &weight);
            if (failure) {
                free(pixels);
                return failure;
            }
            uint32_t color = color_lerp(options->low, options->high, weight);
            *out++ = (uint8_t)(color >> 24);
            *out++ = (uint8_t)(color >> 16);
            *out++ = (uint8_t)(color >> 8);
            *out++ = (uint8_t)color;
        }
    }
    return image_take_pixels(width, height, pixels, result);
}
