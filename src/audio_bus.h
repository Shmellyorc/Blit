#ifndef BLIT_AUDIO_BUS_H
#define BLIT_AUDIO_BUS_H

#include "audio.h"

#include <miniaudio.h>

enum { AUDIO_BUS_LIMIT = 64, AUDIO_BUS_EFFECT_LIMIT = 16, AUDIO_EFFECT_LIMIT = 128 };

typedef struct AudioEffect AudioEffect;

typedef struct AudioBus {
    ma_node_base direct;
    ma_node_base input;
    ma_node_base output;
    struct AudioBus *parent;
    AudioEffect *effects[AUDIO_BUS_EFFECT_LIMIT];
    size_t effect_count;
    Text name;
    float volume;
    bool muted;
    bool solo;
} AudioBus;

typedef struct {
    ma_node_graph *graph;
    AudioBus *items[AUDIO_BUS_LIMIT];
    size_t count;
    size_t effect_count;
    int64_t last_effect;
} AudioBuses;

const char *audio_buses_init(AudioBuses *buses, ma_node_graph *graph);
void audio_buses_destroy(AudioBuses *buses);
AudioBus *audio_buses_find(const AudioBuses *buses, Text name);
const char *audio_buses_create(AudioBuses *buses, Text name, AudioBus *parent);
const char *audio_buses_rename(AudioBuses *buses, AudioBus *bus, Text name);
const char *audio_buses_route(AudioBuses *buses, AudioBus *bus, AudioBus *parent);
void audio_buses_remove(AudioBuses *buses, AudioBus *bus);
void audio_buses_refresh(AudioBuses *buses);
const char *audio_bus_add_effect(AudioBuses *buses, AudioBus *bus, const AudioEffectOptions *options, int64_t *id);
const char *audio_bus_remove_effect(AudioBuses *buses, AudioBus *bus, int64_t id);
const char *audio_bus_move_effect(AudioBus *bus, int64_t id, int64_t position);
void audio_bus_clear_effects(AudioBuses *buses, AudioBus *bus);

#endif
