#ifndef BLIT_XPACK_H
#define BLIT_XPACK_H

#include "program_image.h"
#include "publish_manifest.h"
#include "vfs.h"

typedef struct {
    PublishManifest manifest;
    Archive *archive;
    int64_t id;
    size_t first_module, module_count;
    bool allow_scripts;
} XPack;

typedef struct {
    XPack **data;
    size_t count;
    size_t capacity;
} XPacks;

const char *xpack_mount(XPacks *packs, Vfs *vfs, const Program *game, Archive *base_archive,
                        const char *path, const uint8_t *key, bool overlay, bool allow_scripts, int64_t *id);
const char *xpack_unmount(XPacks *packs, Vfs *vfs, int64_t id);
void xpacks_destroy(XPacks *packs);
XPack *xpack_find(const XPacks *packs, int64_t id);
bool xpack_image(const XPack *pack, const char *root, Program *program, Diagnostic *diag);
Module *xpack_module(const Program *program, size_t first, size_t count, Text relative);

#endif
