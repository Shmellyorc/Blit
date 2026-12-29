#ifndef BLIT_NOISE_H
#define BLIT_NOISE_H

#include "bytecode.h"
#include "image.h"

typedef struct {
    Vec2 scale, offset;
    NativeId kind;
    uint64_t seed;
    int64_t octaves;
    double lacunarity, gain;
    uint32_t low, high;
    bool seamless;
} NoiseTexture;

const char *noise_sample(NativeId kind, double x, double y, uint64_t seed, double *result);
const char *noise_fractal(NativeId kind, double x, double y, uint64_t seed, int64_t octaves,
                          double lacunarity, double gain, double *result);

const char *noise_texture_weight(Vec2 position, int width, int height, const NoiseTexture *options, double *result);
const char *noise_texture(int width, int height, const NoiseTexture *options, Image **result);

#endif
