#ifndef BLIT_PROJECT_MANIFEST_H
#define BLIT_PROJECT_MANIFEST_H

#include "paths.h"

#define BLIT_PROJECT_FILE "blit.project"
#define BLIT_LEGACY_PUBLISH_FILE "publish.json"

// The caller owns *path. A present but unusable manifest is an error, not a miss.
int project_manifest_at(const char *directory, const char *name, char **path);
// Start at a resolved directory. ENOENT means no canonical manifest was found.
int project_manifest_find(const char *directory, char **path);
bool project_manifest_canonical(const char *path);

#endif
