#ifndef BLIT_PUBLISH_FILES_H
#define BLIT_PUBLISH_FILES_H

#include "publish_manifest.h"

typedef struct {
    FileNames scripts;
    FileNames assets;
} PublishFiles;

bool publish_files_collect(const char *root, const PublishSettings *settings, PublishFiles *files,
                           Diagnostic *diag);
bool publish_files_validate_ui(const char *root, const PublishFiles *files, Diagnostic *diag);
int publish_output_path(const char *root, Text relative, char **absolute);

#endif
