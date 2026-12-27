#ifndef BLIT_PUBLISH_MANIFEST_H
#define BLIT_PUBLISH_MANIFEST_H

#include "feature_tags.h"

typedef enum {
    PUBLISH_LINUX_X64, PUBLISH_LINUX_ARM64, PUBLISH_WINDOWS_X64, PUBLISH_WINDOWS_ARM64,
    PUBLISH_MACOS_UNIVERSAL, PUBLISH_WEB_WASM32, PUBLISH_WEB_WASM64, PUBLISH_TARGET_COUNT,
} PublishTarget;

typedef enum {
#define BLIT_WEB_MEMORY(id, name, wasm32, wasm64) PUBLISH_MEMORY_##id,
#include "publish_memory.def"
#undef BLIT_WEB_MEMORY
    PUBLISH_MEMORY_COUNT,
} PublishMemory;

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
    PublishMemory memory;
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
const char *publish_memory_name(PublishMemory memory);
uint32_t publish_memory_pages(PublishTarget target, PublishMemory memory);
PublishMemory publish_memory_variant(PublishTarget target, PublishMemory memory);
bool publish_id_valid(Text id);
void publish_default_id(Text name, char id[96]);
bool publish_manifest_load(PublishManifest *manifest, const char *path, Text default_name, bool xpack,
                          Diagnostic *diag);
// Takes ownership of bytes, including when validation fails.
bool publish_manifest_decode(PublishManifest *manifest, const char *path, FileBytes bytes, bool xpack,
                            Text default_name, Diagnostic *diag);
void publish_manifest_destroy(PublishManifest *manifest);

#endif
