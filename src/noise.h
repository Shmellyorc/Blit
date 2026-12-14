#ifndef BLIT_NOISE_H
#define BLIT_NOISE_H

#include "bytecode.h"

const char *noise_sample(NativeId kind, double x, double y, uint64_t seed, double *result);
const char *noise_fractal(NativeId kind, double x, double y, uint64_t seed, int64_t octaves,
                          double lacunarity, double gain, double *result);

#endif
