#include "ui_theme_asset.h"

#include <stdlib.h>

static const char *set_skin(UiMediaCache *cache, const char *root, UiThemeResource *theme,
                            const UiThemeRuleRecord *rule, const UiThemePaintRecord *skin)
{
    UiPartPaint paint = {.color = skin->color, .patch = skin->has_patch ? &skin->patch : NULL};
    Image *slice = NULL;
    const char *error = NULL;
    if (skin->image.length) {
        error = ui_media_image(cache, root, skin->image, &paint.image);
        if (!error && skin->has_region) {
            Rect box = skin->region;
            error = image_slice(paint.image, (int)box.x, (int)box.y, (int)box.width, (int)box.height, &slice);
            paint.image = slice;
        }
    }
    if (!error) error = ui_theme_set_part(theme, (UiKind)rule->control, (UiPart)skin->part, (UiPartState)skin->state,
                                         rule->variation, &paint);
    image_destroy(slice);
    return error;
}

static bool missing_resource(UiMediaCache *cache, Value missing, Text path)
{
    Value entry;
    return missing.kind == VALUE_DICT && path.length &&
           heap_dict_get(&cache->index, missing, value_string(path), &entry) == HEAP_OK &&
           entry.kind == VALUE_BOOL && entry.as.boolean;
}

static const char *prepare(UiMediaCache *cache, const char *root, const UiThemeDefinition *definition, Value missing,
                           bool authoring, UiThemeResource **result, char detail[UI_THEME_ASSET_ERROR_BYTES])
{
    UiThemeResource *theme = ui_theme_create();
    if (!theme) return "out of memory preparing UI theme";
    const char *error = NULL;
    Image *error_image = NULL;
    for (uint32_t i = 0; !error && i < definition->count; ++i) {
        const UiThemeRuleRecord *rule = &definition->rules[i];
        UiThemeStyle style = rule->style;
        Text resource = rule->font;
        if (resource.length && !missing_resource(cache, missing, resource)) {
            error = ui_media_font(cache, root, resource, &style.font);
            style.set_font = !error;
            if (authoring) error = NULL;
        }
        if (!error && (style.fields || style.text_fields || style.set_font))
            error = ui_theme_set_style(theme, (UiKind)rule->control, rule->variation, &style);
        if (!error && rule->colors.defined)
            error = ui_theme_set_colors(theme, (UiKind)rule->control, rule->variation, &rule->colors);
        for (uint32_t j = 0; !error && j < rule->paint_count; ++j) {
            const UiThemePaintRecord *paint = &rule->paints[j];
            resource = paint->image;
            if (!missing_resource(cache, missing, resource)) error = set_skin(cache, root, theme, rule, paint);
            if (error && authoring && resource.length) {
                error = error_image ? NULL : ui_asset_error_image(&error_image);
                if (!error) {
                    UiPartPaint placeholder = {.image = error_image};
                    error = ui_theme_set_part(theme, (UiKind)rule->control, (UiPart)paint->part,
                                              (UiPartState)paint->state, rule->variation, &placeholder);
                }
            }
        }
        if (error) {
            Text kind = ui_control_names[rule->control];
            snprintf(detail, UI_THEME_ASSET_ERROR_BYTES, "rule %.*s%s%.*s: %s%s%.*s",
                     (int)kind.length, kind.data, rule->variation.length ? "/" : "",
                     (int)rule->variation.length, rule->variation.data ? rule->variation.data : "",
                     error, resource.length ? " -> " : "", (int)resource.length, resource.data ? resource.data : "");
            error = detail;
        }
    }
    if (error) ui_theme_release(theme);
    else *result = theme;
    image_destroy(error_image);
    return error;
}

const char *ui_theme_prepare(UiAssets assets, const UiThemeDefinition *definition, UiThemeResource **result,
                              const UiThemeDefinition *repair_from, StringBuilder *resource_path,
                              char detail[UI_THEME_ASSET_ERROR_BYTES])
{
    UiMediaCache cache = {.assets = assets};
    const char *root = assets.vfs->root;
    Value missing = {0};
    const char *error = repair_from ? ui_theme_check_repair_resources(root, definition, repair_from, &cache.index,
                                                                     &missing, resource_path) :
                                      ui_theme_check_resources(root, definition, resource_path);
    if (!error) error = prepare(&cache, root, definition, missing, false, result, detail);
    ui_media_destroy(&cache);
    return error;
}

const char *ui_theme_load_cached(UiMediaCache *cache, const char *root, Text path, UiThemeResource **result,
                           char detail[UI_THEME_ASSET_ERROR_BYTES])
{
    return ui_theme_load_cached_mode(cache, root, path, false, result, detail);
}

const char *ui_theme_prepare_draft(UiAssets assets, const UiThemeDefinition *definition, UiThemeResource **result,
                                  char detail[UI_THEME_ASSET_ERROR_BYTES])
{
    UiMediaCache cache = {.assets = assets};
    const char *error = prepare(&cache, assets.vfs->root, definition, (Value){0}, true, result, detail);
    ui_media_destroy(&cache);
    return error;
}

const char *ui_theme_load_cached_mode(UiMediaCache *cache, const char *root, Text path, bool authoring,
                                      UiThemeResource **result, char detail[UI_THEME_ASSET_ERROR_BYTES])
{
    if (!ui_theme_path(path)) return "expected a .uitheme asset path";
    char *asset_root = NULL;
    FileBytes bytes = {0};
    UiThemeDefinition theme = {0};
    const char *error = ui_asset_read_definition(cache->assets.vfs, root, path, UI_THEME_FILE_LIMIT, &bytes, &asset_root);
    if (!error) error = ui_theme_decode(&bytes, &theme);
    if (!error) error = prepare(cache, asset_root ? asset_root : root, &theme, (Value){0}, authoring, result, detail);
    arena_destroy(&theme.arena);
    free(bytes.data);
    free(asset_root);
    return error;
}

const char *ui_theme_load(UiAssets assets, const char *root, Text path, UiThemeResource **result,
                           char detail[UI_THEME_ASSET_ERROR_BYTES])
{
    UiMediaCache cache = {.assets = assets};
    const char *error = ui_theme_load_cached(&cache, root, path, result, detail);
    ui_media_destroy(&cache);
    return error;
}
