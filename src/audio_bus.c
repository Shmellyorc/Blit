#include "audio_bus.h"

#include <stdlib.h>
#include <string.h>

static void process_bus(ma_node *node, const float **input, ma_uint32 *frames_in, float **output, ma_uint32 *frames_out)
{
    // The graph has already mixed the input into the output of a passthrough node.
    (void)node;
    (void)input;
    (void)frames_in;
    (void)output;
    (void)frames_out;
}

static const ma_node_vtable passthrough = {process_bus, NULL, 1, 1, MA_NODE_FLAG_PASSTHROUGH};

static ma_result init_bus_node(ma_node_graph *graph, ma_node_base *node)
{
    ma_uint32 channels = AUDIO_CHANNELS;
    ma_node_config config = ma_node_config_init();
    config.vtable = &passthrough;
    config.pInputChannels = &channels;
    config.pOutputChannels = &channels;
    return ma_node_init(graph, &config, NULL, node);
}

static void destroy_bus(AudioBuses *buses, AudioBus *bus)
{
    audio_bus_clear_effects(buses, bus);
    ma_node_uninit(&bus->output, NULL);
    ma_node_uninit(&bus->input, NULL);
    ma_node_uninit(&bus->direct, NULL);
    free((char *)bus->name.data);
    free(bus);
}

static const char *new_bus_name(AudioBuses *buses, const AudioBus *existing, Text name, Text *copy)
{
    if (!name.length || name.length > 64 || memchr(name.data, '\0', name.length)) {
        return "audio bus names must contain 1..64 bytes and no NUL";
    }
    AudioBus *found = audio_buses_find(buses, name);
    if (found && found != existing) {
        return "an audio bus with that name already exists";
    }
    char *data = malloc(name.length);
    if (!data) {
        return "out of memory allocating audio bus name";
    }
    memcpy(data, name.data, name.length);
    *copy = (Text){data, name.length};
    return NULL;
}

static ma_result init_bus_nodes(AudioBuses *buses, AudioBus *bus)
{
    ma_result status = init_bus_node(buses->graph, &bus->direct);
    if (status != MA_SUCCESS) {
        return status;
    }
    status = init_bus_node(buses->graph, &bus->input);
    if (status != MA_SUCCESS) {
        ma_node_uninit(&bus->direct, NULL);
        return status;
    }
    status = init_bus_node(buses->graph, &bus->output);
    if (status != MA_SUCCESS) {
        ma_node_uninit(&bus->input, NULL);
        ma_node_uninit(&bus->direct, NULL);
        return status;
    }
    ma_node_attach_output_bus(&bus->direct, 0, &bus->input, 0);
    ma_node_attach_output_bus(&bus->input, 0, &bus->output, 0);
    ma_node *destination = bus->parent ? &bus->parent->input : ma_node_graph_get_endpoint(buses->graph);
    ma_node_attach_output_bus(&bus->output, 0, destination, 0);
    return MA_SUCCESS;
}

const char *audio_buses_init(AudioBuses *buses, ma_node_graph *graph)
{
    buses->graph = graph;
    return audio_buses_create(buses, text_from_cstr("Master"), NULL);
}

void audio_buses_destroy(AudioBuses *buses)
{
    for (size_t i = buses->count; i > 0; --i) {
        destroy_bus(buses, buses->items[i - 1]);
    }
    *buses = (AudioBuses){0};
}

AudioBus *audio_buses_find(const AudioBuses *buses, Text name)
{
    for (size_t i = 0; i < buses->count; ++i) {
        if (text_equal(buses->items[i]->name, name)) {
            return buses->items[i];
        }
    }
    return NULL;
}

const char *audio_buses_create(AudioBuses *buses, Text name, AudioBus *parent)
{
    if (buses->count == AUDIO_BUS_LIMIT) {
        return "audio supports at most 64 buses including Master";
    }
    AudioBus *bus = calloc(1, sizeof *bus);
    if (!bus) {
        return "out of memory creating audio bus";
    }
    const char *failure = new_bus_name(buses, NULL, name, &bus->name);
    if (failure) {
        free(bus);
        return failure;
    }
    bus->parent = parent;
    bus->volume = 1;
    ma_result status = init_bus_nodes(buses, bus);
    if (status != MA_SUCCESS) {
        free((char *)bus->name.data);
        free(bus);
        return ma_result_description(status);
    }
    buses->items[buses->count++] = bus;
    audio_buses_refresh(buses);
    return NULL;
}

const char *audio_buses_rename(AudioBuses *buses, AudioBus *bus, Text name)
{
    if (!bus->parent) {
        return "Master cannot be renamed";
    }
    Text copy;
    const char *failure = new_bus_name(buses, bus, name, &copy);
    if (!failure) {
        free((char *)bus->name.data);
        bus->name = copy;
    }
    return failure;
}

static bool in_subtree(const AudioBus *bus, const AudioBus *root)
{
    for (; bus; bus = bus->parent) {
        if (bus == root) {
            return true;
        }
    }
    return false;
}

const char *audio_buses_route(AudioBuses *buses, AudioBus *bus, AudioBus *parent)
{
    if (!bus->parent) {
        return "Master cannot be rerouted";
    }
    if (in_subtree(parent, bus)) {
        return "audio bus routing cannot contain a cycle";
    }
    if (bus->parent != parent) {
        ma_result status = ma_node_attach_output_bus(&bus->output, 0, &parent->input, 0);
        if (status != MA_SUCCESS) {
            return ma_result_description(status);
        }
        bus->parent = parent;
        audio_buses_refresh(buses);
    }
    return NULL;
}

void audio_buses_remove(AudioBuses *buses, AudioBus *bus)
{
    size_t index = 0;
    for (size_t i = 0; i < buses->count; ++i) {
        AudioBus *child = buses->items[i];
        if (child == bus) {
            index = i;
        } else if (child->parent == bus) {
            ma_node_attach_output_bus(&child->output, 0, &bus->parent->input, 0);
            child->parent = bus->parent;
        }
    }
    --buses->count;
    memmove(buses->items + index, buses->items + index + 1, (buses->count - index) * sizeof *buses->items);
    destroy_bus(buses, bus);
    audio_buses_refresh(buses);
}

void audio_buses_refresh(AudioBuses *buses)
{
    const AudioBus *solos[AUDIO_BUS_LIMIT];
    size_t count = 0;
    for (size_t i = 0; i < buses->count; ++i) {
        if (buses->items[i]->solo) {
            solos[count++] = buses->items[i];
        }
    }
    for (size_t i = 0; i < buses->count; ++i) {
        AudioBus *bus = buses->items[i];
        bool direct = count == 0;
        bool through = direct;
        for (size_t solo = 0; solo < count && !direct; ++solo) {
            direct = in_subtree(bus, solos[solo]);
            through |= direct || in_subtree(solos[solo], bus);
        }
        ma_node_set_output_bus_volume(&bus->direct, 0, direct ? 1.0f : 0.0f);
        ma_node_set_output_bus_volume(&bus->output, 0, through && !bus->muted ? bus->volume : 0.0f);
    }
}
