#ifndef BLIT_PUBLISH_MANIFEST_H
#define BLIT_PUBLISH_MANIFEST_H

#include "feature_tags.h"

typedef enum {
    PUBLISH_LINUX_X64, PUBLISH_LINUX_ARM64, PUBLISH_WINDOWS_X64, PUBLISH_WINDOWS_ARM64,
    PUBLISH_MACOS_UNIVERSAL, PUBLISH_WEB_WASM32, PUBLISH_WEB_WASM64, PUBLISH_TARGET_COUNT,
} PublishTarget;

typedef struct {
    Text *data;
    size_t count;
} PublishPaths;

typedef struct {
    Text id;
    Text range;
} PackDependency;

typedef struct {
    Text entry, output;
    PublishPaths includes, excludes, scripts;
    bool has_includes;
    bool debug, embedded, compression, encryption;
} PublishSettings;

typedef struct {
    Text name;
    PublishTarget target;
    PublishSettings settings;
    FeatureTags tags;
} PublishProfile;

typedef struct {
    Source source;
    FileBytes bytes;
    Heap heap;
    Value document;
    Arena arena;
    char fallback_id[96];
    Text name, id, version, author, description, icon, category;
    Text game, game_version, mount;
    PackDependency *dependencies;
    size_t dependency_count;
    PublishSettings settings;
    PublishProfile *profiles;
    size_t profile_count;
    unsigned targets;
    bool console;
} PublishManifest;

const char *publish_target_name(PublishTarget target);
PublishTarget publish_target_parse(Text name);
PublishTarget publish_host_target(void);
HostPlatform publish_target_platform(PublishTarget target);
bool publish_id_valid(Text id);
void publish_default_id(Text name, char id[96]);
bool publish_manifest_load(PublishManifest *manifest, const char *path, Text default_name, bool xpack,
                          Diagnostic *diag);
// Takes ownership of bytes, including when validation fails.
bool publish_manifest_decode(PublishManifest *manifest, const char *path, FileBytes bytes, bool xpack,
                            Text default_name, Diagnostic *diag);
void publish_manifest_destroy(PublishManifest *manifest);

#endif
