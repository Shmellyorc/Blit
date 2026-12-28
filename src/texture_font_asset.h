#ifndef BLIT_TEXTURE_FONT_ASSET_H
#define BLIT_TEXTURE_FONT_ASSET_H

#include "font.h"
#include "image.h"
#include "vfs.h"

typedef struct {
    char *image;
    char *characters;
    size_t character_bytes;
    TextureFontOptions options;
} TextureFontAsset;

bool texture_font_asset_path(Text path);
const char *texture_font_asset_read(const Vfs *vfs, const char *file, TextureFontAsset *definition);
void texture_font_asset_destroy(TextureFontAsset *definition);
// On a sheet read or decode failure, the caller takes ownership of the sheet path.
const char *texture_font_asset_load(const Vfs *vfs, ImageCache *images, FontStore *fonts,
                                    const char *file, const char *root, Font **result, char **failed_sheet);

#endif
