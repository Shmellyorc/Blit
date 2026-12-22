#include "asset_paths.h"
#include "archive.h"
#include "paths.h"

#include <ft2build.h>
#include FT_CONFIG_OPTIONS_H

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

const NativeAssetPath *native_asset_path(NativeId id, size_t parameter)
{
    #define FILES ASSET_PATH_FILE
    #define DIRS ASSET_PATH_DIRECTORY
    #define LOCAL ASSET_PATH_REQUIRE_LOCAL
    #define STRICT ASSET_PATH_CASE_SENSITIVE
    #define WRITE ASSET_PATH_OUTPUT
    #define IMAGE_EXTENSIONS "png,jpg,jpeg,bmp,webp"
    #define SOUND_EXTENSIONS "wav,flac,mp3,ogg"
    #ifdef FT_CONFIG_OPTION_USE_BROTLI
    #define WOFF_EXTENSIONS "woff,woff2"
    #else
    #define WOFF_EXTENSIONS "woff"
    #endif
    #define PATH(base, extensions, flags) {ASSET_PATH_##base, extensions, flags, 0}
    #define AUTHOR(extensions, flags, root) {ASSET_PATH_RELATIVE, extensions, FILES | STRICT | (flags), root}
    static const NativeAssetPath paths[NATIVE_COUNT][3] = {
        [NATIVE_PATH_JOIN] = {PATH(PROJECT, NULL, FILES | DIRS), {ASSET_PATH_PROJECT, NULL, FILES | DIRS, 1}},
        [NATIVE_PATH_NORMALIZE] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_PATH_BASENAME] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_PATH_DIRNAME] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_PATH_EXTENSION] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_PATH_IS_ABSOLUTE] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_PATH_RESOLVE] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_FS_OPEN] = {PATH(PROJECT, NULL, FILES)},
        [NATIVE_FS_READ_TEXT] = {PATH(PROJECT, NULL, FILES)},
        [NATIVE_FS_READ_BYTES] = {PATH(PROJECT, NULL, FILES)},
        [NATIVE_FS_WRITE_TEXT] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_FS_WRITE_BYTES] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_FS_APPEND_TEXT] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_FS_APPEND_BYTES] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_FS_LIST] = {PATH(PROJECT, NULL, DIRS)},
        [NATIVE_FS_EXISTS] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_FS_INFO] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_FS_MKDIR] = {PATH(PROJECT, NULL, DIRS | WRITE)},
        [NATIVE_FS_REMOVE] = {PATH(PROJECT, NULL, FILES | DIRS)},
        [NATIVE_FS_COPY] = {PATH(PROJECT, NULL, FILES), PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_FS_MOVE] = {PATH(PROJECT, NULL, FILES), PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_BINARY_LOAD] = {PATH(PROJECT, NULL, FILES)},
        [NATIVE_BINARY_LOAD_CHECKED] = {PATH(PROJECT, NULL, FILES)},
        [NATIVE_BINARY_SAVE] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_CHECKED_SAVE] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_ARCHIVE_OPEN] = {PATH(PROJECT, NULL, FILES)},
        [NATIVE_ARCHIVE_CREATE] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_ARCHIVE_ADD] = {[1] = PATH(VIRTUAL, NULL, FILES)},
        [NATIVE_ARCHIVE_ADD_FILE] = {[1] = PATH(VIRTUAL, NULL, FILES)},
        [NATIVE_ARCHIVE_INFO] = {[1] = PATH(VIRTUAL, NULL, FILES | DIRS)},
        [NATIVE_ARCHIVE_READ] = {[1] = PATH(VIRTUAL, NULL, FILES)},
        [NATIVE_ARCHIVE_STREAM] = {[1] = PATH(VIRTUAL, NULL, FILES)},
        [NATIVE_ARCHIVE_MOUNT] = {[1] = PATH(RELATIVE, NULL, DIRS)},
        [NATIVE_XPACK_INSPECT] = {PATH(PROJECT, "xpack", FILES)},
        [NATIVE_XPACK_MOUNT] = {PATH(PROJECT, "xpack", FILES)},
        [NATIVE_XPACK_ADD_SCENE] = {[1] = PATH(VIRTUAL, "bl", FILES)},
        [NATIVE_STEAM_WORKSHOP_MOUNT] = {[1] = PATH(VIRTUAL, "xpack", FILES)},
        [NATIVE_STEAM_CLOUD_READ] = {PATH(VIRTUAL, NULL, FILES)},
        [NATIVE_STEAM_CLOUD_WRITE] = {PATH(VIRTUAL, NULL, FILES | WRITE)},
        [NATIVE_SYSTEM_OPEN_FOLDER] = {PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_SYSTEM_OPEN_FILE] = {[1] = PATH(CURRENT, NULL, FILES | DIRS)},
        [NATIVE_SYSTEM_SAVE_FILE] = {[1] = PATH(CURRENT, NULL, FILES | DIRS | WRITE)},
        [NATIVE_SYSTEM_OPEN_FOLDER_DIALOG] = {[1] = PATH(CURRENT, NULL, DIRS)},
        [NATIVE_IMAGE_LOAD] = {PATH(PROJECT, IMAGE_EXTENSIONS, FILES)},
        [NATIVE_IMAGE_SAVE] = {[1] = PATH(PROJECT, IMAGE_EXTENSIONS, FILES | WRITE)},
        [NATIVE_FONT_CREATE] = {PATH(PROJECT, IMAGE_EXTENSIONS, FILES)},
        [NATIVE_FONT_LOAD] = {PATH(PROJECT, "ttf,ttc,otf,otc," WOFF_EXTENSIONS ",bdf,pcf,pfa,pfb,cff,cid,fnt,fon,texturefont", FILES)},
        [NATIVE_AUDIO_LOAD] = {PATH(PROJECT, SOUND_EXTENSIONS, FILES)},
        [NATIVE_AUDIO_STREAM] = {PATH(PROJECT, SOUND_EXTENSIONS, FILES)},
        [NATIVE_INPUT_LOAD_BINDINGS] = {PATH(PROJECT, NULL, FILES)},
        [NATIVE_INPUT_SAVE_BINDINGS] = {PATH(PROJECT, NULL, FILES | WRITE)},
        [NATIVE_TILEMAP_LOAD] = {PATH(PROJECT, "tmj,json,ldtk,ldtkl", FILES)},
        [NATIVE_TILEMAP_LOAD_WORLD] = {PATH(PROJECT, "ldtk,world,json", FILES)},
        [NATIVE_UI_LOAD] = {PATH(PROJECT, "ui", FILES | STRICT)},
        [NATIVE_UI_BLUEPRINT] = {PATH(PROJECT, "ui", FILES | STRICT)},
        [NATIVE_UI_READ_BLUEPRINT] = {AUTHOR("ui", LOCAL, 2), PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_CHECK_BLUEPRINT] = {AUTHOR("ui", LOCAL, 2), PATH(CURRENT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_SAVE_BLUEPRINT] = {AUTHOR("ui", WRITE, 3), [2] = PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_PREVIEW_BLUEPRINT] = {AUTHOR("ui", 0, 3), [2] = PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_LOAD_THEME] = {PATH(PROJECT, "uitheme", FILES | STRICT)},
        [NATIVE_UI_READ_THEME] = {AUTHOR("uitheme", LOCAL, 2), PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_SAVE_THEME] = {AUTHOR("uitheme", WRITE, 3), [2] = PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_PREVIEW_THEME] = {[1] = PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_READ_DEFINITIONS] = {AUTHOR("blitdefs", LOCAL, 2), PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_SAVE_DEFINITIONS] = {AUTHOR("blitdefs", WRITE, 3), [2] = PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_ASSET_REVISION] = {AUTHOR("ui,uitheme,blitdefs", 0, 2), PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_OPEN_PROJECT] = {PATH(CURRENT, "ui,uiproject", FILES | DIRS | STRICT)},
        [NATIVE_UI_SAVE_PROJECT] = {PATH(CURRENT, "uiproject", FILES | STRICT | WRITE)},
        [NATIVE_UI_REBUILD_PROJECT] = {[1] = PATH(VIRTUAL, "ui,blitdefs", FILES)},
        [NATIVE_UI_FILEDIALOG] = {PATH(PROJECT, NULL, DIRS | LOCAL)},
        [NATIVE_UI_SET_FILE_DIALOG_LOCATION] = {[1] = PATH(VIRTUAL, NULL, DIRS)},
        [NATIVE_SCENE_ADD] = {PATH(SCENE, "bl", FILES | STRICT)},
        [NATIVE_SCENE_GET] = {PATH(SCENE, "bl", FILES | STRICT)},
        [NATIVE_SCENE_REPLACE] = {[1] = PATH(SCENE, "bl", FILES | STRICT)},
        [NATIVE_RESOURCE_WATCH] = {[1] = PATH(PROJECT, IMAGE_EXTENSIONS "," SOUND_EXTENSIONS,
                                             FILES | LOCAL | ASSET_PATH_CONFINED)},
        [NATIVE_RESOURCE_PRELOAD] = {PATH(PROJECT, IMAGE_EXTENSIONS, FILES | ASSET_PATH_ARRAY),
                                    PATH(PROJECT, SOUND_EXTENSIONS, FILES | ASSET_PATH_ARRAY)},
        [NATIVE_LOCALE_LOAD] = {PATH(PROJECT, "json", FILES)},
    };
    #undef AUTHOR
    #undef PATH
    #undef WOFF_EXTENSIONS
    #undef SOUND_EXTENSIONS
    #undef IMAGE_EXTENSIONS
    #undef WRITE
    #undef STRICT
    #undef LOCAL
    #undef DIRS
    #undef FILES
    static const NativeAssetPath certificate = {ASSET_PATH_PROJECT, "pem,crt,cer,ca-bundle", ASSET_PATH_FILE, 0};
    if ((id == NATIVE_HTTP_START && parameter == 7) || (id == NATIVE_WS_OPEN && parameter == 4)) return &certificate;
    if (id >= NATIVE_COUNT || parameter >= sizeof paths[0] / sizeof *paths[0]) return NULL;
    const NativeAssetPath *path = &paths[id][parameter];
    return path->flags ? path : NULL;
}

bool asset_path_extension(const NativeAssetPath *metadata, const char *path)
{
    if (!metadata->extensions) return true;
    Text extension = path_extension(path);
    const char *first = metadata->extensions;
    while (*first) {
        size_t size = strcspn(first, ",");
        if (size == extension.length) {
            size_t i = 0;
            while (i < size) {
                unsigned char letter = (unsigned char)extension.data[i];
                if (!(metadata->flags & ASSET_PATH_CASE_SENSITIVE)) letter = (unsigned char)tolower(letter);
                if (letter != (unsigned char)first[i]) break;
                ++i;
            }
            if (i == size) return true;
        }
        first += size;
        if (*first) ++first;
    }
    return false;
}

static char *resolve_path(const NativeAssetPath *metadata, const char *project, Text root,
                          Text input, bool directory, bool destination)
{
    if (metadata->base == ASSET_PATH_VIRTUAL) return NULL;
    if (metadata->base == ASSET_PATH_SCENE && input.length && input.data[0] == '/') {
        ++input.data;
        --input.length;
    }
    if (metadata->base == ASSET_PATH_SCENE && input.length &&
        (memchr(input.data, '\\', input.length) || memchr(input.data, ':', input.length))) return NULL;
    if (metadata->base == ASSET_PATH_RELATIVE && (metadata->flags & ASSET_PATH_FILE)) {
        if (directory && input.length && input.data[input.length - 1] == '/') --input.length;
        if ((!directory || !text_equal(input, text_from_cstr("."))) && !archive_path_valid(input)) return NULL;
    }
    char *relative = NULL, *base = NULL, *candidate = NULL;
    if (path_normalize(input, &relative)) return NULL;
    bool confined = metadata->base == ASSET_PATH_SCENE || metadata->base == ASSET_PATH_RELATIVE;
    if (confined && (path_root_length(relative) || !strcmp(relative, "..") || !strncmp(relative, "../", 3))) {
        free(relative);
        return NULL;
    }
    if (root.data) {
        if (project && !path_project(project, root, &candidate)) {
            base = path_real(candidate, true);
            if (!base && destination && (errno == ENOENT || errno == ENOTDIR)) {
                base = candidate;
                candidate = NULL;
            }
        }
        free(candidate);
        candidate = NULL;
        if (!base) {
            free(relative);
            return NULL;
        }
    }
    const char *origin = base ? base : project;
    if (metadata->base == ASSET_PATH_CURRENT) {
        candidate = relative;
        relative = NULL;
    } else if (!origin || path_project(origin, text_from_cstr(relative), &candidate)) {
        candidate = NULL;
    }
    char *actual = candidate;
    if (!destination) {
        actual = candidate ? path_real(candidate, directory) : NULL;
        if (actual && (confined || (metadata->flags & ASSET_PATH_CONFINED)) && !path_contains(origin, actual)) {
            free(actual);
            actual = NULL;
        }
        free(candidate);
    }
    free(relative);
    free(base);
    return actual;
}

char *asset_path_resolve(const NativeAssetPath *metadata, const char *project, Text root,
                         Text input, bool directory)
{
    return resolve_path(metadata, project, root, input, directory, false);
}

char *asset_path_destination(const NativeAssetPath *metadata, const char *project, Text root,
                             Text input, bool directory)
{
    if (metadata->base != ASSET_PATH_PROJECT && metadata->base != ASSET_PATH_RELATIVE) return NULL;
    char *path = resolve_path(metadata, project, root, input, directory, true);
    if (path && !directory && !asset_path_extension(metadata, path)) {
        free(path);
        path = NULL;
    }
    return path;
}
