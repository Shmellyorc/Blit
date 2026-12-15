#ifndef BLIT_PROFILER_H
#define BLIT_PROFILER_H

#include "audio.h"
#include "graphics.h"
#include "heap.h"
#include "physics.h"
#include "program.h"

typedef struct {
    uint64_t calls;
    uint64_t self_ns;
    uint64_t children_ns;
} CallMetrics;

typedef struct {
    char *file;
    char *name;
    size_t line;
    CallMetrics count;
} FunctionMetrics;

typedef struct {
    uint64_t wall_ns;
    uint64_t cpu_ns;
    uint64_t gpu_ns;
    uint64_t gpu_submissions;
    uint64_t gpu_timed;
    uint64_t draw_calls;
    uint64_t sprites;
    uint64_t allocations;
    uint64_t releases;
    uint64_t physics_steps;
    uint64_t audio_frames;
    size_t atlas_pages;
    size_t live_objects;
    size_t heap_bytes;
    size_t number;
    bool wall_valid;
} FrameMetrics;

typedef struct Profiler {
    FunctionMetrics *functions;
    size_t function_capacity;
    size_t function_count;
    CallMetrics *native;
    FrameMetrics *frames;
    size_t frame_capacity;
    size_t sample_count;
    size_t sample_limit;
    size_t warmup;
    size_t presented;
    size_t peak_sampled_bytes;
    size_t live_before_teardown;
    uint64_t released_before_teardown;
    uint64_t start_wall;
    uint64_t start_cpu;
    uint64_t elapsed_wall;
    uint64_t elapsed_cpu;
    FrameMetrics baseline;
    FrameMetrics last;
    HeapMetrics heap;
    AudioMetrics audio;
    PhysicsMetrics physics;
    GraphicsMetrics graphics;
    RenderMetrics render;
    CallMetrics animation_ticks;
    CallMetrics particle_ticks;
    uint64_t tilemap_items;
    uint64_t jit_compiled;
    uint64_t jit_unsupported;
    uint64_t jit_calls;
    uint64_t jit_fallbacks;
    uint64_t jit_compile_ns;
    bool jit_enabled;
    uint64_t aot_calls;
    uint64_t aot_fallbacks;
    bool aot_enabled;
    char renderer[64];
    bool complete;
    bool cpu_clock;
    bool audio_counter;
} Profiler;

bool profiler_init(Profiler *profile, size_t warmup, size_t samples, bool gpu);
void profiler_destroy(Profiler *profile);
bool profiler_cpu(Profiler *profile, uint64_t *sample);
bool profiler_enter(Profiler *profile, const Function *fn);
void profiler_leave(Profiler *profile, uint32_t index, uint64_t self, uint64_t children);
void profiler_call(Profiler *profile, CallMetrics *metrics, uint64_t start, bool timed);
void profiler_native(Profiler *profile, uint32_t id, uint64_t start, bool timed);
void profiler_begin_window(Profiler *profile, const Graphics *graphics);
void profiler_frame(Profiler *profile, const Graphics *graphics, const Heap *heap);
void profiler_before_teardown(Profiler *profile, const Graphics *graphics, const Heap *heap);
void profiler_finish(Profiler *profile);
bool profiler_write(FILE *out, const Profiler *profile, int exit_status);

#endif
