#include "profiler.h"
#include "runtime_clock.h"
#include "wire.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

static char *copy_text(Text text)
{
    char *copy = malloc(text.length + 1);
    if (copy) {
        if (text.length) {
            memcpy(copy, text.data, text.length);
        }
        copy[text.length] = '\0';
    }
    return copy;
}

bool profiler_init(Profiler *profile, size_t warmup, size_t samples, bool gpu)
{
    *profile = (Profiler){.warmup = warmup, .sample_limit = samples, .complete = true};
    profile->graphics.measure_gpu = gpu;
    profile->audio_counter = atomic_is_lock_free(&profile->audio.frames) &&
                             atomic_is_lock_free(&profile->audio.callbacks);
    profile->native = calloc(NATIVE_COUNT, sizeof *profile->native);
    if (!profile->native || !runtime_clock_now(&profile->start_wall)) {
        free(profile->native);
        profile->native = NULL;
        return false;
    }
    profile->cpu_clock = runtime_clock_thread_cpu(&profile->start_cpu);
    return true;
}

void profiler_destroy(Profiler *profile)
{
    for (size_t i = 0; i < profile->function_count; ++i) {
        free(profile->functions[i].file);
        free(profile->functions[i].name);
    }
    free(profile->functions);
    free(profile->native);
    free(profile->frames);
    *profile = (Profiler){0};
}

bool profiler_cpu(Profiler *profile, uint64_t *sample)
{
    if (!profile->cpu_clock) {
        return false;
    }
    if (!runtime_clock_thread_cpu(sample)) {
        profile->cpu_clock = false;
        return false;
    }
    return true;
}

bool profiler_enter(Profiler *profile, const Function *fn)
{
    size_t index = fn->index;
    if (index >= profile->function_count) {
        size_t count = index + 1;
        if (!reserve(&profile->functions, &profile->function_capacity, count, sizeof *profile->functions)) {
            profile->complete = false;
            return false;
        }
        memset(profile->functions + profile->function_count, 0,
               (count - profile->function_count) * sizeof *profile->functions);
        profile->function_count = count;
    }
    FunctionMetrics *row = &profile->functions[index];
    if (!row->file) {
        const Source *source = &fn->module->source;
        char *file = copy_text(text_from_cstr(source->path));
        char *name = copy_text(fn->name.length ? fn->name : text_from_cstr("<closure>"));
        if (!file || !name) {
            free(file);
            free(name);
            profile->complete = false;
            return false;
        }
        row->file = file;
        row->name = name;
        row->line = source_position(source, fn->span.start).line;
    }
    ++row->count.calls;
    return true;
}

void profiler_leave(Profiler *profile, uint32_t index, uint64_t self, uint64_t children)
{
    profile->functions[index].count.self_ns += self;
    profile->functions[index].count.children_ns += children;
}

void profiler_call(Profiler *profile, CallMetrics *metrics, uint64_t start, bool timed)
{
    ++metrics->calls;
    uint64_t end;
    if (timed && profiler_cpu(profile, &end) && end >= start) {
        metrics->self_ns += end - start;
    }
}

void profiler_native(Profiler *profile, uint32_t id, uint64_t start, bool timed)
{
    profiler_call(profile, &profile->native[id], start, timed);
}

static FrameMetrics sample(Profiler *profile, const Graphics *graphics)
{
    FrameMetrics frame = {
        .gpu_ns = profile->graphics.gpu_completion_ns,
        .gpu_submissions = profile->graphics.gpu_submissions,
        .gpu_timed = profile->graphics.gpu_timed,
        .draw_calls = graphics_draw_count(graphics),
        .sprites = profile->graphics.sprites,
        .allocations = profile->heap.allocations,
        .releases = profile->heap.releases,
        .physics_steps = profile->physics.steps,
        .audio_frames = atomic_load_explicit(&profile->audio.frames, memory_order_relaxed),
        .atlas_pages = graphics_atlas_pages(graphics),
    };
    frame.wall_valid = runtime_clock_now(&frame.wall_ns);
    if (!frame.wall_valid) {
        profile->complete = false;
    }
    profiler_cpu(profile, &frame.cpu_ns);
    return frame;
}

void profiler_begin_window(Profiler *profile, const Graphics *graphics)
{
    const char *driver = graphics_driver(graphics);
    if (driver) {
        snprintf(profile->renderer, sizeof profile->renderer, "%s", driver);
    }
    profile->baseline = sample(profile, graphics);
}

static uint64_t difference(uint64_t after, uint64_t before)
{
    return after >= before ? after - before : 0;
}

void profiler_frame(Profiler *profile, const Graphics *graphics, const Heap *heap)
{
    FrameMetrics after = sample(profile, graphics);
    FrameMetrics before = profile->baseline;
    profile->baseline = after;
    ++profile->presented;
    if (profile->presented <= profile->warmup || profile->sample_count == profile->sample_limit) {
        return;
    }
    FrameMetrics frame = {
        .number = profile->presented,
        .wall_ns = difference(after.wall_ns, before.wall_ns),
        .wall_valid = after.wall_valid && before.wall_valid,
        .cpu_ns = difference(after.cpu_ns, before.cpu_ns),
        .gpu_ns = difference(after.gpu_ns, before.gpu_ns),
        .gpu_submissions = difference(after.gpu_submissions, before.gpu_submissions),
        .gpu_timed = difference(after.gpu_timed, before.gpu_timed),
        .draw_calls = difference(after.draw_calls, before.draw_calls),
        .sprites = difference(after.sprites, before.sprites),
        .allocations = difference(after.allocations, before.allocations),
        .releases = difference(after.releases, before.releases),
        .physics_steps = difference(after.physics_steps, before.physics_steps),
        .audio_frames = difference(after.audio_frames, before.audio_frames),
        .atlas_pages = after.atlas_pages,
        .live_objects = heap->live,
        .heap_bytes = heap_usage(heap).bytes,
    };
    if (!reserve(&profile->frames, &profile->frame_capacity, profile->sample_count + 1, sizeof *profile->frames)) {
        profile->complete = false;
        return;
    }
    profile->frames[profile->sample_count++] = frame;
    if (frame.heap_bytes > profile->peak_sampled_bytes) {
        profile->peak_sampled_bytes = frame.heap_bytes;
    }
}

void profiler_before_teardown(Profiler *profile, const Graphics *graphics, const Heap *heap)
{
    profile->last = sample(profile, graphics);
    profile->live_before_teardown = heap->live;
    profile->released_before_teardown = profile->heap.releases;
    size_t bytes = heap_usage(heap).bytes;
    if (bytes > profile->peak_sampled_bytes) {
        profile->peak_sampled_bytes = bytes;
    }
}

void profiler_finish(Profiler *profile)
{
    uint64_t wall, cpu;
    if (runtime_clock_now(&wall)) {
        profile->elapsed_wall = difference(wall, profile->start_wall);
    } else {
        profile->complete = false;
    }
    if (profiler_cpu(profile, &cpu)) {
        profile->elapsed_cpu = difference(cpu, profile->start_cpu);
    }
}

static bool json_text(FILE *out, const char *text)
{
    WireOutput value = {0};
    wire_cstr(&value, text);
    bool ok = false;
    if (!value.failed) {
        Text encoded = string_text(value.builder.string);
        ok = fwrite(encoded.data, 1, encoded.length, out) == encoded.length;
    }
    string_builder_destroy(&value.builder);
    return ok;
}

static void nullable_time(FILE *out, bool timed, uint64_t ns)
{
    if (timed) {
        fprintf(out, "%" PRIu64, ns);
    } else {
        fputs("null", out);
    }
}

static void write_frame(FILE *out, const Profiler *profile, const FrameMetrics *frame)
{
    fprintf(out, "{\"frame\":%zu,\"wallNs\":", frame->number);
    nullable_time(out, frame->wall_valid, frame->wall_ns);
    fputs(",\"threadCpuNs\":", out);
    nullable_time(out, profile->cpu_clock, frame->cpu_ns);
    fputs(",\"gpuCompletionNs\":", out);
    nullable_time(out, frame->gpu_timed != 0, frame->gpu_ns);
    fprintf(out, ",\"gpuSubmissions\":%" PRIu64 ",\"gpuTimedSubmissions\":%" PRIu64
                 ",\"drawCalls\":%" PRIu64 ",\"sprites\":%" PRIu64 ",\"atlasPages\":%zu"
                 ",\"allocations\":%" PRIu64 ",\"releases\":%" PRIu64
                 ",\"liveObjects\":%zu,\"liveHeapBytes\":%zu,\"physicsSteps\":%" PRIu64
                 ",\"audioMixedFrames\":%" PRIu64 "}",
            frame->gpu_submissions, frame->gpu_timed, frame->draw_calls, frame->sprites, frame->atlas_pages,
            frame->allocations, frame->releases, frame->live_objects, frame->heap_bytes,
            frame->physics_steps, frame->audio_frames);
}

static bool write_calls(FILE *out, const Profiler *profile)
{
    fputs(",\"functions\":[", out);
    bool any = false;
    for (size_t i = 0; i < profile->function_count; ++i) {
        const FunctionMetrics *fn = &profile->functions[i];
        if (!fn->count.calls) {
            continue;
        }
        fputs(any ? ",{\"name\":" : "{\"name\":", out);
        if (!json_text(out, fn->name)) {
            return false;
        }
        fputs(",\"file\":", out);
        if (!json_text(out, fn->file)) {
            return false;
        }
        fprintf(out, ",\"line\":%zu,\"calls\":%" PRIu64 ",\"selfCpuNs\":", fn->line, fn->count.calls);
        nullable_time(out, profile->cpu_clock, fn->count.self_ns);
        fputs(",\"inclusiveCpuNs\":", out);
        nullable_time(out, profile->cpu_clock, fn->count.self_ns + fn->count.children_ns);
        fputc('}', out);
        any = true;
    }
    fputs("],\"native\":[", out);
    any = false;
    size_t libraries_count;
    const NativeLibrary *libraries = native_libraries(&libraries_count);
    for (size_t i = 0; i < NATIVE_COUNT; ++i) {
        const CallMetrics *native = &profile->native[i];
        if (!native->calls) {
            continue;
        }
        fputs(any ? ",{\"name\":" : "{\"name\":", out);
        if (!json_text(out, natives[i].name.data)) {
            return false;
        }
        for (size_t lib = 0; lib < libraries_count; ++lib) {
            if (i >= libraries[lib].first && i <= libraries[lib].last) {
                fputs(",\"library\":", out);
                if (!json_text(out, libraries[lib].name.data)) {
                    return false;
                }
                break;
            }
        }
        fprintf(out, ",\"calls\":%" PRIu64 ",\"inclusiveCpuNs\":", native->calls);
        nullable_time(out, profile->cpu_clock, native->self_ns);
        fputc('}', out);
        any = true;
    }
    fputc(']', out);
    return !ferror(out);
}

bool profiler_write(FILE *out, const Profiler *profile, int exit_status)
{
    fprintf(out, "{\"version\":1,\"exitCode\":%d,\"complete\":%s,\"wallNs\":%" PRIu64 ",\"threadCpuNs\":",
            exit_status, profile->complete ? "true" : "false", profile->elapsed_wall);
    nullable_time(out, profile->cpu_clock, profile->elapsed_cpu);
    fprintf(out, ",\"warmupFrames\":%zu,\"presentedFrames\":%zu,\"sampledFrames\":%zu",
            profile->presented < profile->warmup ? profile->presented : profile->warmup,
            profile->presented, profile->sample_count);
    fprintf(out, ",\"heap\":{\"allocations\":%" PRIu64 ",\"releases\":%" PRIu64
            ",\"releasesBeforeTeardown\":%" PRIu64 ",\"liveBeforeTeardown\":%zu,\"peakLiveObjects\":%zu"
            ",\"peakSampledLiveBytes\":%zu}",
            profile->heap.allocations, profile->heap.releases, profile->released_before_teardown,
            profile->live_before_teardown, profile->heap.peak_live, profile->peak_sampled_bytes);
    fputs(",\"graphics\":{\"driver\":", out);
    if (profile->renderer[0]) {
        if (!json_text(out, profile->renderer)) {
            return false;
        }
    } else {
        fputs("null", out);
    }
    fprintf(out, ",\"gpuRequested\":%s,\"drawCalls\":%" PRIu64 ",\"sprites\":%" PRIu64
                 ",\"atlasPages\":%zu,\"gpuSubmissions\":%" PRIu64 ",\"gpuTimedSubmissions\":%" PRIu64
                 ",\"gpuCompletionNs\":",
            profile->graphics.measure_gpu ? "true" : "false", profile->last.draw_calls,
            profile->graphics.sprites, profile->last.atlas_pages, profile->graphics.gpu_submissions,
            profile->graphics.gpu_timed);
    nullable_time(out, profile->graphics.gpu_timed != 0, profile->graphics.gpu_completion_ns);
    const RenderMetrics *render = &profile->render;
    fprintf(out, ",\"batches\":%" PRIu64 ",\"textureSwitches\":%" PRIu64 ",\"vertexUploads\":%" PRIu64
                 ",\"textureUploads\":%" PRIu64 ",\"uploadBytes\":%" PRIu64 ",\"tilemapItems\":%" PRIu64,
            render->batches, render->texture_switches, render->vertex_uploads,
            render->texture_uploads, render->upload_bytes, profile->tilemap_items);
    fprintf(out, "},\"physics\":{\"steps\":%" PRIu64 ",\"timedSteps\":%" PRIu64 ",\"threadCpuNs\":",
            profile->physics.steps, profile->physics.timed_steps);
    nullable_time(out, profile->physics.timed_steps != 0, profile->physics.cpu_ns);
    fprintf(out, "},\"animation\":{\"schedulerTicks\":%" PRIu64 ",\"threadCpuNs\":", profile->animation_ticks.calls);
    nullable_time(out, profile->cpu_clock && profile->animation_ticks.calls, profile->animation_ticks.self_ns);
    fprintf(out, "},\"particles\":{\"schedulerTicks\":%" PRIu64 ",\"threadCpuNs\":", profile->particle_ticks.calls);
    nullable_time(out, profile->cpu_clock && profile->particle_ticks.calls, profile->particle_ticks.self_ns);
    fprintf(out, "},\"audio\":{\"countersAvailable\":%s,\"mixedFrames\":%" PRIu64 ",\"callbacks\":%" PRIu64 "}",
            profile->audio_counter ? "true" : "false",
            atomic_load_explicit(&profile->audio.frames, memory_order_relaxed),
            atomic_load_explicit(&profile->audio.callbacks, memory_order_relaxed));
    fprintf(out, ",\"jit\":{\"enabled\":%s,\"compiledFunctions\":%" PRIu64 ",\"unsupportedFunctions\":%" PRIu64
                 ",\"nativeCalls\":%" PRIu64 ",\"fallbackCalls\":%" PRIu64 ",\"compileWallNs\":%" PRIu64 "}",
            profile->jit_enabled ? "true" : "false", profile->jit_compiled, profile->jit_unsupported,
            profile->jit_calls, profile->jit_fallbacks, profile->jit_compile_ns);
    fprintf(out, ",\"aot\":{\"enabled\":%s,\"nativeCalls\":%" PRIu64 ",\"fallbackCalls\":%" PRIu64 "}",
            profile->aot_enabled ? "true" : "false", profile->aot_calls, profile->aot_fallbacks);
    if (!write_calls(out, profile)) {
        return false;
    }
    fputs(",\"frames\":[", out);
    for (size_t i = 0; i < profile->sample_count; ++i) {
        if (i) {
            fputc(',', out);
        }
        write_frame(out, profile, &profile->frames[i]);
    }
    return fputs("]}\n", out) != EOF && fflush(out) == 0 && !ferror(out);
}
