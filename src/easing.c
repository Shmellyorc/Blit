#include "easing.h"

#include <math.h>

static double bounce_out(double t)
{
    double phase = t * 2.75;
    if (phase < 1.0) {
        return phase * phase;
    }
    if (phase < 2.0) {
        phase -= 1.5;
        return phase * phase + 0.75;
    }
    if (phase < 2.5) {
        phase -= 2.25;
        return phase * phase + 0.9375;
    }
    phase -= 2.625;
    return phase * phase + 0.984375;
}

static double ease_in(NativeId curve, double t)
{
    if (t == 0.0 || t == 1.0) {
        return t;
    }
    switch (curve) {
    case NATIVE_EASE_IN_SINE: {
        double sine = sin(0.7853981633974483096 * t);
        return 2.0 * sine * sine;
    }
    case NATIVE_EASE_IN_QUAD: return t * t;
    case NATIVE_EASE_IN_CUBIC: return t * t * t;
    case NATIVE_EASE_IN_QUART: return (t * t) * (t * t);
    case NATIVE_EASE_IN_QUINT: return (t * t) * (t * t) * t;
    case NATIVE_EASE_IN_EXPO: return expm1(6.931471805599453094 * t) / 1023.0;
    case NATIVE_EASE_IN_CIRC: return t * t / (1.0 + sqrt((1.0 - t) * (1.0 + t)));
    case NATIVE_EASE_IN_BACK: return t * t * (2.70158 * t - 1.70158);
    case NATIVE_EASE_IN_BOUNCE: return 1.0 - bounce_out(1.0 - t);
    case NATIVE_EASE_IN_ELASTIC: {
        double wave = exp2(10.0 * (t - 1.0)) * cos((1.0 - t) * 25.13274122871834591);
        return (wave - 0x1p-10) / (1.0 - 0x1p-10);
    }
    default: return t;
    }
}

double easing_sample(NativeId curve, double amount)
{
    double t = fmin(1.0, fmax(0.0, amount));
    if (t == 0.0 || t == 1.0 || curve == NATIVE_EASE_LINEAR) {
        return t;
    }
    unsigned direction = (unsigned)(curve - NATIVE_EASE_IN_SINE) % 3;
    NativeId base = (NativeId)((unsigned)curve - direction);
    if (direction == 0) {
        return ease_in(base, t);
    }
    if (direction == 1) {
        return 1.0 - ease_in(base, 1.0 - t);
    }
    return t <= 0.5 ? 0.5 * ease_in(base, 2.0 * t) : 1.0 - 0.5 * ease_in(base, 2.0 * (1.0 - t));
}
