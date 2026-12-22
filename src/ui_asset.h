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
    const char *image_error, *font_error;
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

typedef struct {
    char *image;
    char *characters;
    size_t character_bytes;
    TextureFontOptions options;
} UiTextureFont;

bool ui_texture_font_path(Text path);
const char *ui_texture_font_read(const Vfs *vfs, const char *file, UiTextureFont *definition);
void ui_texture_font_destroy(UiTextureFont *definition);
const char *ui_texture_font_load(UiAssets assets, const char *file, const char *root, Font **result);

const char *ui_media_image(UiMediaCache *cache, const char *root, Text name, const Image **result);
const char *ui_media_font(UiMediaCache *cache, const char *root, Text name, const Font **result);
void ui_media_destroy(UiMediaCache *cache);
const char *ui_asset_error_image(Image **image);
const char *ui_asset_read_definition(const Vfs *vfs, const char *root, Text name, size_t limit,
                                     FileBytes *bytes, char **asset_root);
int ui_asset_read_local(const char *file, size_t limit, FileBytes *bytes);
enum { UI_ASSET_REVISION_SIZE = 33 };
const char *ui_asset_revision(const char *root, Text path, char revision[UI_ASSET_REVISION_SIZE]);
void ui_asset_revision_bytes(const FileBytes *bytes, char revision[UI_ASSET_REVISION_SIZE]);
const char *ui_asset_write_project(const char *root, Text path, const FileBytes *bytes, const Text *expected);

#endif
