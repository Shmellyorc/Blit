#ifndef BLIT_UI_THEME_ASSET_H
#define BLIT_UI_THEME_ASSET_H

#include "ui_asset.h"
#include "ui_registry.h"
#include "string_value.h"

#define UI_THEME_FILE_LIMIT ((size_t)8 * 1024 * 1024)
enum {
    UI_THEME_RULE_LIMIT = 2048, UI_THEME_PAINT_LIMIT = 16384, UI_THEME_VARIATION_LIMIT = 128,
    UI_THEME_ASSET_ERROR_BYTES = 512,
};

typedef struct {
    Text image;
    Rect region;
    NinepatchValue patch;
    uint32_t color;
    uint8_t part, state;
    bool has_region, has_patch;
} UiThemePaintRecord;

typedef struct {
    Text variation, font;
    UiThemeStyle style;
    UiTheme colors;
    UiThemePaintRecord *paints;
    uint32_t paint_count;
    uint8_t control;
} UiThemeRuleRecord;

typedef struct {
    Arena arena;
    UiThemeRuleRecord *rules;
    uint32_t count;
} UiThemeDefinition;

extern const Text ui_theme_color_names[UI_COLOR_COUNT];
bool ui_theme_path(Text path);
bool ui_theme_image_region(Rect region);
int ui_theme_rule_order(const void *left, const void *right);
int ui_theme_paint_order(const void *left, const void *right);
const char *ui_theme_encode(UiThemeDefinition *theme, FileBytes *bytes);
const char *ui_theme_decode(const FileBytes *bytes, UiThemeDefinition *theme);
const char *ui_theme_read_project(const char *root, Text path, FileBytes *bytes, UiThemeDefinition *definition);
const char *ui_theme_visit_assets(const UiThemeDefinition *definition,
                                  const char *(*visit)(void *context, Text path), void *context);
const char *ui_theme_check_resources(const char *root, const UiThemeDefinition *definition, StringBuilder *detail);
const char *ui_theme_check_repair_resources(const char *root, const UiThemeDefinition *definition,
                                            const UiThemeDefinition *previous, Heap *heap, Value *missing,
                                            StringBuilder *detail);
const char *ui_theme_load(UiAssets assets, const char *root, Text path, UiThemeResource **result,
                           char detail[UI_THEME_ASSET_ERROR_BYTES]);
const char *ui_theme_load_cached(UiMediaCache *cache, const char *root, Text path, UiThemeResource **result,
                                 char detail[UI_THEME_ASSET_ERROR_BYTES]);
const char *ui_theme_load_cached_mode(UiMediaCache *cache, const char *root, Text path, bool authoring,
                                      UiThemeResource **result, char detail[UI_THEME_ASSET_ERROR_BYTES]);
const char *ui_theme_prepare_draft(UiAssets assets, const UiThemeDefinition *definition, UiThemeResource **result,
                                  char detail[UI_THEME_ASSET_ERROR_BYTES]);
const char *ui_theme_prepare(UiAssets assets, const UiThemeDefinition *definition, UiThemeResource **result,
                              const UiThemeDefinition *repair_from, StringBuilder *resource_path,
                              char detail[UI_THEME_ASSET_ERROR_BYTES]);

#endif
