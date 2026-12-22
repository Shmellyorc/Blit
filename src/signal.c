#include "blit_signal.h"

#include <stdlib.h>

SignalState *signal_create(const SignalInfo *definition)
{
    SignalState *signal = calloc(1, sizeof *signal);
    if (signal) {
        signal->definition = definition;
    }
    return signal;
}

void signal_destroy(SignalState *signal)
{
    if (!signal) {
        return;
    }
    for (size_t i = 0; i < signal->count; ++i) {
        value_release(signal->listeners[i].callback);
    }
    free(signal->listeners);
    free(signal->forwards);
    free(signal);
}

bool signal_connect(SignalState *signal, Value listener, uint64_t scene)
{
    for (size_t i = 0; i < signal->count; ++i) {
        SignalListener entry = signal->listeners[i];
        if (entry.registrar == scene && value_equal(entry.callback, listener)) {
            return true;
        }
    }
    if (signal->count == SIZE_MAX ||
        !reserve(&signal->listeners, &signal->capacity, signal->count + 1, sizeof *signal->listeners)) {
        return false;
    }
    value_retain(listener);
    signal->listeners[signal->count++] = (SignalListener){listener, scene};
    return true;
}

static void remove_disconnected(SignalState *signal)
{
    size_t count = 0;
    for (size_t i = 0; i < signal->count; ++i) {
        if (signal->listeners[i].callback.kind != VALUE_VOID) {
            signal->listeners[count++] = signal->listeners[i];
        }
    }
    signal->count = count;
}

void signal_disconnect(SignalState *signal, Value listener, uint64_t scene)
{
    for (size_t i = 0; i < signal->count; ++i) {
        SignalListener *entry = &signal->listeners[i];
        if (entry->registrar == scene && value_equal(entry->callback, listener)) {
            value_release(entry->callback);
            *entry = (SignalListener){0};
            if (!signal->emitting) {
                remove_disconnected(signal);
            }
            return;
        }
    }
}

static bool listener_uses_scene(SignalListener listener, uint64_t scene)
{
    return listener.callback.kind != VALUE_VOID &&
        (listener.registrar == scene || value_script_scene(listener.callback) == scene);
}

bool signal_has_scene(const SignalState *signal, uint64_t scene)
{
    for (size_t i = 0; i < signal->count; ++i) {
        if (listener_uses_scene(signal->listeners[i], scene)) {
            return true;
        }
    }
    return false;
}

void signal_disconnect_scene(SignalState *signal, uint64_t scene)
{
    for (size_t i = 0; i < signal->count; ++i) {
        SignalListener *entry = &signal->listeners[i];
        if (listener_uses_scene(*entry, scene)) {
            value_release(entry->callback);
            *entry = (SignalListener){0};
        }
    }
    if (!signal->emitting) {
        remove_disconnected(signal);
    }
}

size_t signal_begin(SignalState *signal)
{
    ++signal->emitting;
    return signal->count;
}

void signal_end(SignalState *signal)
{
    if (--signal->emitting == 0) {
        remove_disconnected(signal);
    }
}
