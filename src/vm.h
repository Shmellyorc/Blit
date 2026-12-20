#ifndef BLIT_VM_H
#define BLIT_VM_H

#include "program.h"
#include "vm_debug.h"
#include "archive.h"
#include "native_abi.h"
#include "feature_tags.h"

typedef struct Profiler Profiler;
// A null stage probes for already loaded scene code without compiling it.
typedef bool (*VmSourceSceneLoader)(Program *stage, const Program *base, const Types *types, Text path,
                                    Module **entry, Diagnostic *diag);

typedef struct {
    Text name;
    const Source *source;
    Span span;
} BlitTest;

typedef struct {
    BlitTest *data;
    size_t count;
    size_t capacity;
} BlitTests;

typedef struct {
    BlitTests *discovered;
    const BlitTest *expected;
    size_t selected;
    size_t registered;
    size_t leaks;
} VmTest;

typedef struct {
    bool virtual_time;
    bool debug_memory;
    bool crash_report;
    bool jit;
    const NativeModule *aot;
    DiagnosticStyle diagnostics;
    const VmDebugger *debugger;
    const char *record_input;
    const char *replay_input;
    Profiler *profile;
    Archive *base_archive;
    FeatureTags features;
    VmSourceSceneLoader source_scene_loader;
    size_t argument_count;
    char **arguments;
    VmTest *test;
} VmOptions;

int vm_run(const Program *program, FILE *output, FILE *errors, const VmOptions *options);
int vm_run_source(const Program *program, FILE *output, FILE *errors, const VmOptions *options);
#ifdef __EMSCRIPTEN__
typedef int (*VmBrowserDone)(void *context, int status);
int vm_run_browser(const Program *program, FILE *output, FILE *errors, const VmOptions *options,
                   VmBrowserDone done, void *context, bool *deferred);
#endif

#endif
