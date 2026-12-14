#ifndef BLIT_PUBLISH_PLATFORM_H
#define BLIT_PUBLISH_PLATFORM_H

#include "publish_manifest.h"

const char *publish_copy_executable(const char *source, const char *destination);
const char *publish_linux_metadata(const PublishManifest *manifest, const char *launcher,
                                    const char *desktop, const char *icon, const char *project_root);
const char *publish_macos_metadata(const PublishManifest *manifest, const char *launcher,
                                    const char *plist, const char *icon, const char *project_root);
const char *publish_icon(const char *root, Text path, int size, FileBytes *png);
const char *publish_windows_resources(const PublishManifest *manifest, const char *source, const char *output,
                                       const char *launcher, const char *project);

#endif
