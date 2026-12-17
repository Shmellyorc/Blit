#ifndef BLIT_ASSET_PATHS_H
#define BLIT_ASSET_PATHS_H

#include "bytecode.h"

typedef enum {
    ASSET_PATH_PROJECT, ASSET_PATH_RELATIVE, ASSET_PATH_SCENE, ASSET_PATH_CURRENT, ASSET_PATH_VIRTUAL,
} AssetPathBase;

enum {
    ASSET_PATH_FILE = 1, ASSET_PATH_DIRECTORY = 2, ASSET_PATH_REQUIRE_LOCAL = 4,
    ASSET_PATH_CASE_SENSITIVE = 8, ASSET_PATH_OUTPUT = 16, ASSET_PATH_ARRAY = 32,
    ASSET_PATH_CONFINED = 64,
};

typedef struct NativeAssetPath {
    AssetPathBase base;
    const char *extensions;
    unsigned flags;
    unsigned root_argument; // One-based index of an optional directory override.
} NativeAssetPath;

const NativeAssetPath *native_asset_path(NativeId id, size_t parameter);
bool asset_path_extension(const NativeAssetPath *metadata, const char *path);
char *asset_path_resolve(const NativeAssetPath *metadata, const char *project, Text root,
                         Text input, bool directory);
char *asset_path_destination(const NativeAssetPath *metadata, const char *project, Text root,
                             Text input, bool directory);

#endif
