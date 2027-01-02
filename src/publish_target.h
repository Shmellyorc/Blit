#ifndef BLIT_PUBLISH_TARGET_H
#define BLIT_PUBLISH_TARGET_H

#include "publish_manifest.h"

typedef struct {
    char *player;
    char *root;
    FileNames libraries;
    FileBytes notices;
} RuntimeBundle;

enum { BROWSER_RUNTIME_PLAYER_INDEX = 4, BROWSER_RUNTIME_FILE_COUNT = 6 };
extern const char *const browser_runtime_files[BROWSER_RUNTIME_FILE_COUNT];

bool runtime_bundle_find(PublishTarget target, PublishMemory memory, bool console, bool string_addition,
                         RuntimeBundle *bundle, Diagnostic *diag);
bool runtime_check_native(const RuntimeBundle *bundle, const char *path, PublishTarget target, Diagnostic *diag);
void runtime_bundle_destroy(RuntimeBundle *bundle);

#endif
