#ifndef BLIT_JIT_H
#define BLIT_JIT_H

#include "native_function.h"

typedef int64_t (*JitCode)(const NativeArgument *arguments, int64_t *result);
typedef struct JitEntry JitEntry;
typedef struct Profiler Profiler;

typedef struct {
    void *context;
    JitEntry *entries;
    size_t capacity;
} Jit;

bool jit_available(void);
JitCode jit_function(Jit *jit, const Program *program, const Function *fn, Profiler *profile);
void jit_destroy(Jit *jit);

#endif
