#ifndef BLIT_UI_ASSET_H
#define BLIT_UI_ASSET_H

#include "font.h"
#include "image.h"
#include "heap.h"
#include "vfs.h"

typedef struct {
    const Vfs *vfs;
    ImageCache *images;
    FontStore *fonts;
} UiAssets;

typedef struct {
    char *path;
    Image *image;
    Font *font;
} UiMedia;

typedef struct {
    UiAssets assets;
    Heap index;
    Value paths;
    struct {
        UiMedia *data;
        size_t count, capacity;
    } entries;
} UiMediaCache;

const char *ui_media_image(UiMediaCache *cache, const char *root, Text name, const Image **result);
const char *ui_media_font(UiMediaCache *cache, const char *root, Text name, const Font **result);
void ui_media_destroy(UiMediaCache *cache);
const char *ui_asset_read_definition(const Vfs *vfs, const char *root, Text name, size_t limit,
                                     FileBytes *bytes, char **asset_root);
int ui_asset_read_local(const char *file, size_t limit, FileBytes *bytes);
const char *ui_asset_write_project(const char *root, Text path, const FileBytes *bytes);

#endif
