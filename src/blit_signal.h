#ifndef BLIT_SIGNAL_H
#define BLIT_SIGNAL_H

#include "bytecode.h"

typedef struct {
    Value callback;
    uint64_t registrar;
} SignalListener;

typedef struct {
    ObjectHandle owner;
    uint32_t signal;
} SignalForward;

typedef struct SignalState {
    const SignalInfo *definition;
    SignalListener *listeners;
    size_t count;
    size_t capacity;
    size_t emitting;
    SignalForward *forwards;
    size_t forward_count, forward_capacity;
    ObjectHandle contract_owner;
    uint32_t contract_signal;
} SignalState;

SignalState *signal_create(const SignalInfo *definition);
void signal_destroy(SignalState *signal);
bool signal_connect(SignalState *signal, Value listener, uint64_t scene);
void signal_disconnect(SignalState *signal, Value listener, uint64_t scene);
void signal_disconnect_scene(SignalState *signal, uint64_t scene);
bool signal_has_scene(const SignalState *signal, uint64_t scene);
size_t signal_begin(SignalState *signal);
void signal_end(SignalState *signal);

#endif
