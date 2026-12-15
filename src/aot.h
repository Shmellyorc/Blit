#ifndef BLIT_AOT_H
#define BLIT_AOT_H

#include "native_abi.h"
#include "program_image.h"

typedef struct {
    void *library;
    const NativeModule *module;
} AotModule;

const char *aot_open(AotModule *result, const char *path, const Program *program, const FileBytes *image);
void aot_close(AotModule *module);
const char *aot_build(const Program *program, const FileBytes *image, const char *compiler, const char *path,
                      bool automatic, bool *built);

#endif
