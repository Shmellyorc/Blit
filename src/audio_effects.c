#include "audio_bus.h"

#include <ma_reverb_node.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    ma_node_base node;
    float *samples;
    size_t length;
    size_t cursor;
    float wet;
    float dry;
    float feedback;
} DelayEffect;

typedef struct {
    ma_node_base node;
    float threshold;
    float exponent;
    float attack;
    float release;
    float makeup;
    float gain;
} DynamicsEffect;

struct AudioEffect {
    ma_node *node;
    AudioEffectKind kind;
    int64_t id;
};

static bool between(double value, double minimum, double maximum)
{
    return value >= minimum && value <= maximum;
}

static void process_delay(ma_node *node, const float **input, ma_uint32 *frames_in, float **output, ma_uint32 *frames_out)
{
    (void)frames_in;
    DelayEffect *delay = node;
    const float *source = input[0];
    float *target = output[0];
    size_t length = (size_t)*frames_out * AUDIO_CHANNELS;
    for (size_t i = 0; i < length; ++i) {
        float sample = source[i];
        float delayed = delay->samples[delay->cursor];
        target[i] = delay->dry * sample + delay->wet * delayed;
        float feedback = sample + delay->feedback * delayed;
        delay->samples[delay->cursor] = isfinite(feedback) ? feedback : 0.0f;
        if (++delay->cursor == delay->length) {
            delay->cursor = 0;
        }
    }
}

static void process_dynamics(ma_node *node, const float **input, ma_uint32 *frames_in, float **output, ma_uint32 *frames_out)
{
    (void)input;
    (void)frames_in;
    DynamicsEffect *dynamics = node;
    float *buffer = output[0];
    float gain = dynamics->gain;
    for (size_t frame = 0; frame < *frames_out; ++frame) {
        float *stereo = buffer + frame * AUDIO_CHANNELS;
        float peak = fmaxf(fabsf(stereo[0]), fabsf(stereo[1]));
        float target = 1.0f;
        if (peak > dynamics->threshold) {
            float ratio = dynamics->threshold / peak;
            target = dynamics->exponent == 1.0f ? ratio : powf(ratio, dynamics->exponent);
        }
        float time = target < gain ? dynamics->attack : dynamics->release;
        gain = target + (gain - target) * time;
        float applied = gain * dynamics->makeup;
        // Dynamics is an in-place passthrough. Contain makeup gain
        // overflow here, just as the graph does for bus amplification.
        float left = stereo[0] * applied, right = stereo[1] * applied;
        stereo[0] = isfinite(left) ? left : 0.0f;
        stereo[1] = isfinite(right) ? right : 0.0f;
    }
    dynamics->gain = gain;
}

static const ma_node_vtable delay_vtable = {process_delay, NULL, 1, 1, MA_NODE_FLAG_CONTINUOUS_PROCESSING};
static const ma_node_vtable dynamics_vtable = {process_dynamics, NULL, 1, 1, MA_NODE_FLAG_PASSTHROUGH};

static ma_result init_effect_node(ma_node_graph *graph, const ma_node_vtable *vtable, ma_node *node)
{
    ma_uint32 channels = AUDIO_CHANNELS;
    ma_node_config config = ma_node_config_init();
    config.vtable = vtable;
    config.pInputChannels = &channels;
    config.pOutputChannels = &channels;
    return ma_node_init(graph, &config, NULL, node);
}

static const char *init_delay(ma_node_graph *graph, DelayEffect *delay, const AudioEffectOptions *options)
{
    if (!between(options->delay.seconds, 1.0 / (double)AUDIO_RATE, 2) || !between(options->delay.wet, 0, 1) ||
        !between(options->delay.dry, 0, 1) || !between(options->delay.feedback, -0.95, 0.95)) {
        return "delay requires one frame to two seconds, wet and dry in 0..1, and feedback in -0.95..0.95";
    }
    delay->length = (size_t)llround(options->delay.seconds * (double)AUDIO_RATE) * AUDIO_CHANNELS;
    delay->samples = calloc(delay->length, sizeof *delay->samples);
    if (!delay->samples) {
        return "out of memory allocating delay samples";
    }
    delay->wet = (float)options->delay.wet;
    delay->dry = (float)options->delay.dry;
    delay->feedback = (float)options->delay.feedback;
    ma_result status = init_effect_node(graph, &delay_vtable, &delay->node);
    if (status != MA_SUCCESS) {
        free(delay->samples);
        return ma_result_description(status);
    }
    return NULL;
}

static const char *init_reverb(ma_node_graph *graph, ma_reverb_node *reverb, const AudioEffectOptions *options)
{
    if (!between(options->reverb.room, 0, 1) || !between(options->reverb.damping, 0, 1) ||
        !between(options->reverb.width, 0, 1) || !between(options->reverb.wet, 0, 1) ||
        !between(options->reverb.dry, 0, 1)) {
        return "reverb room, damping, width, wet and dry must be in 0..1";
    }
    ma_reverb_node_config config = ma_reverb_node_config_init(AUDIO_CHANNELS, AUDIO_RATE);
    ma_result status = ma_reverb_node_init(graph, &config, NULL, reverb);
    if (status != MA_SUCCESS) {
        return ma_result_description(status);
    }
    verblib_set_room_size(&reverb->reverb, (float)options->reverb.room);
    verblib_set_damping(&reverb->reverb, (float)options->reverb.damping);
    verblib_set_width(&reverb->reverb, (float)options->reverb.width);
    verblib_set_wet(&reverb->reverb, (float)options->reverb.wet);
    verblib_set_dry(&reverb->reverb, (float)options->reverb.dry);
    return NULL;
}

static const char *init_filter(ma_node_graph *graph, ma_node *node, const AudioEffectOptions *options)
{
    bool eq = options->kind == AUDIO_EFFECT_EQ;
    double hertz = options->filter.hertz;
    if (!between(hertz, 10, (double)AUDIO_RATE / 2 - 10)) {
        return "filter frequency must be in 10..23990 Hz";
    }
    if (eq) {
        if (!between(options->filter.gain_db, -24, 24) || !between(options->filter.q, 0.1, 16)) {
            return "EQ gain must be in -24..24 dB and Q in 0.1..16";
        }
    } else if (options->filter.order < 1 || options->filter.order > 8 ||
               (options->kind == AUDIO_EFFECT_BANDPASS && options->filter.order % 2 != 0)) {
        return "filter order must be in 1..8 and even for bandpass";
    }
    ma_uint32 order = (ma_uint32)options->filter.order;
    ma_result status;
    switch (options->kind) {
    case AUDIO_EFFECT_LOWPASS: {
        ma_lpf_node_config config = ma_lpf_node_config_init(AUDIO_CHANNELS, AUDIO_RATE, hertz, order);
        status = ma_lpf_node_init(graph, &config, NULL, node);
        break;
    }
    case AUDIO_EFFECT_HIGHPASS: {
        ma_hpf_node_config config = ma_hpf_node_config_init(AUDIO_CHANNELS, AUDIO_RATE, hertz, order);
        status = ma_hpf_node_init(graph, &config, NULL, node);
        break;
    }
    case AUDIO_EFFECT_BANDPASS: {
        ma_bpf_node_config config = ma_bpf_node_config_init(AUDIO_CHANNELS, AUDIO_RATE, hertz, order);
        status = ma_bpf_node_init(graph, &config, NULL, node);
        break;
    }
    default: {
        ma_peak_node_config config = ma_peak_node_config_init(AUDIO_CHANNELS, AUDIO_RATE, options->filter.gain_db,
                                                              options->filter.q, hertz);
        status = ma_peak_node_init(graph, &config, NULL, node);
        break;
    }
    }
    return status == MA_SUCCESS ? NULL : ma_result_description(status);
}

static float smoothing(double seconds)
{
    return seconds > 0 ? (float)exp(-1.0 / (seconds * (double)AUDIO_RATE)) : 0;
}

static const char *init_dynamics(ma_node_graph *graph, DynamicsEffect *effect, const AudioEffectOptions *options)
{
    if (!between(options->dynamics.threshold_db, -90, 0) || !between(options->dynamics.ratio, 1, 64) ||
        !between(options->dynamics.attack, 0, 5) || !between(options->dynamics.release, 0, 5) ||
        !between(options->dynamics.makeup_db, -24, 24)) {
        return "threshold must be in -90..0 dB, ratio in 1..64, times in 0..5 seconds and makeup in -24..24 dB";
    }
    effect->threshold = (float)pow(10.0, options->dynamics.threshold_db / 20.0);
    effect->exponent = options->kind == AUDIO_EFFECT_LIMITER ? 1.0f : (float)(1.0 - 1.0 / options->dynamics.ratio);
    effect->attack = smoothing(options->dynamics.attack);
    effect->release = smoothing(options->dynamics.release);
    effect->makeup = (float)pow(10.0, options->dynamics.makeup_db / 20.0);
    effect->gain = 1;
    ma_result status = init_effect_node(graph, &dynamics_vtable, &effect->node);
    return status == MA_SUCCESS ? NULL : ma_result_description(status);
}

static const size_t effect_sizes[] = {
    [AUDIO_EFFECT_DELAY] = sizeof(DelayEffect), [AUDIO_EFFECT_REVERB] = sizeof(ma_reverb_node),
    [AUDIO_EFFECT_LOWPASS] = sizeof(ma_lpf_node), [AUDIO_EFFECT_HIGHPASS] = sizeof(ma_hpf_node),
    [AUDIO_EFFECT_BANDPASS] = sizeof(ma_bpf_node), [AUDIO_EFFECT_EQ] = sizeof(ma_peak_node),
    [AUDIO_EFFECT_COMPRESSOR] = sizeof(DynamicsEffect), [AUDIO_EFFECT_LIMITER] = sizeof(DynamicsEffect),
};

static const char *new_effect(ma_node_graph *graph, const AudioEffectOptions *options, AudioEffect **result)
{
    if ((size_t)options->kind >= sizeof effect_sizes / sizeof *effect_sizes) {
        return "unsupported audio effect kind";
    }
    AudioEffect *effect = calloc(1, sizeof *effect);
    if (!effect) {
        return "out of memory allocating audio effect";
    }
    effect->kind = options->kind;
    effect->node = calloc(1, effect_sizes[options->kind]);
    if (!effect->node) {
        free(effect);
        return "out of memory allocating audio effect node";
    }
    const char *failure;
    switch (options->kind) {
    case AUDIO_EFFECT_DELAY: failure = init_delay(graph, effect->node, options); break;
    case AUDIO_EFFECT_REVERB: failure = init_reverb(graph, effect->node, options); break;
    case AUDIO_EFFECT_COMPRESSOR: case AUDIO_EFFECT_LIMITER: failure = init_dynamics(graph, effect->node, options); break;
    default: failure = init_filter(graph, effect->node, options); break;
    }
    if (failure) {
        free(effect->node);
        free(effect);
        return failure;
    }
    *result = effect;
    return NULL;
}

static void destroy_effect(AudioEffect *effect)
{
    switch (effect->kind) {
    case AUDIO_EFFECT_DELAY: {
        DelayEffect *delay = effect->node;
        ma_node_uninit(&delay->node, NULL);
        free(delay->samples);
        break;
    }
    case AUDIO_EFFECT_REVERB: ma_reverb_node_uninit(effect->node, NULL); break;
    case AUDIO_EFFECT_LOWPASS: ma_lpf_node_uninit(effect->node, NULL); break;
    case AUDIO_EFFECT_HIGHPASS: ma_hpf_node_uninit(effect->node, NULL); break;
    case AUDIO_EFFECT_BANDPASS: ma_bpf_node_uninit(effect->node, NULL); break;
    case AUDIO_EFFECT_EQ: ma_peak_node_uninit(effect->node, NULL); break;
    case AUDIO_EFFECT_COMPRESSOR: case AUDIO_EFFECT_LIMITER: ma_node_uninit(effect->node, NULL); break;
    }
    free(effect->node);
    free(effect);
}

static size_t effect_index(const AudioBus *bus, int64_t id)
{
    for (size_t i = 0; i < bus->effect_count; ++i) {
        if (bus->effects[i]->id == id) {
            return i;
        }
    }
    return bus->effect_count;
}

static AudioEffect *detach_effect(AudioBus *bus, size_t index)
{
    AudioEffect *effect = bus->effects[index];
    ma_node *previous = index ? bus->effects[index - 1]->node : &bus->input;
    ma_node *next = index + 1 < bus->effect_count ? bus->effects[index + 1]->node : &bus->output;
    ma_node_detach_output_bus(effect->node, 0);
    ma_node_attach_output_bus(previous, 0, next, 0);
    --bus->effect_count;
    memmove(bus->effects + index, bus->effects + index + 1, (bus->effect_count - index) * sizeof *bus->effects);
    return effect;
}

static void insert_effect(AudioBus *bus, AudioEffect *effect, size_t position)
{
    ma_node *previous = position ? bus->effects[position - 1]->node : &bus->input;
    ma_node *next = position < bus->effect_count ? bus->effects[position]->node : &bus->output;
    ma_node_attach_output_bus(effect->node, 0, next, 0);
    ma_node_attach_output_bus(previous, 0, effect->node, 0);
    memmove(bus->effects + position + 1, bus->effects + position, (bus->effect_count - position) * sizeof *bus->effects);
    bus->effects[position] = effect;
    ++bus->effect_count;
}

const char *audio_bus_add_effect(AudioBuses *buses, AudioBus *bus, const AudioEffectOptions *options, int64_t *id)
{
    if (bus->effect_count == AUDIO_BUS_EFFECT_LIMIT || buses->effect_count == AUDIO_EFFECT_LIMIT || buses->last_effect == INT64_MAX) {
        return "audio effect capacity exceeded";
    }
    AudioEffect *effect;
    const char *failure = new_effect(buses->graph, options, &effect);
    if (failure) {
        return failure;
    }
    effect->id = ++buses->last_effect;
    insert_effect(bus, effect, bus->effect_count);
    ++buses->effect_count;
    *id = effect->id;
    return NULL;
}

const char *audio_bus_remove_effect(AudioBuses *buses, AudioBus *bus, int64_t id)
{
    size_t index = effect_index(bus, id);
    if (index == bus->effect_count) {
        return "audio effect does not exist on this bus";
    }
    destroy_effect(detach_effect(bus, index));
    --buses->effect_count;
    return NULL;
}

const char *audio_bus_move_effect(AudioBus *bus, int64_t id, int64_t position)
{
    size_t index = effect_index(bus, id);
    if (index == bus->effect_count) {
        return "audio effect does not exist on this bus";
    }
    if (position < 0 || (uint64_t)position >= bus->effect_count) {
        return "audio effect position is outside the chain";
    }
    if (index != (size_t)position) {
        AudioEffect *effect = detach_effect(bus, index);
        insert_effect(bus, effect, (size_t)position);
    }
    return NULL;
}

void audio_bus_clear_effects(AudioBuses *buses, AudioBus *bus)
{
    if (bus->effect_count) {
        ma_node_detach_output_bus(bus->effects[bus->effect_count - 1]->node, 0);
        ma_node_attach_output_bus(&bus->input, 0, &bus->output, 0);
    }
    while (bus->effect_count) {
        destroy_effect(bus->effects[--bus->effect_count]);
        --buses->effect_count;
    }
}
