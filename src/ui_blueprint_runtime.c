#include "ui_blueprint_runtime.h"
#include "game_clock.h"
#include "paths.h"
#include "ui_file_dialog.h"
#include "ui_internal.h"
#include "ui_theme_asset.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef union {
    Image *image;
    Font *font;
    UiThemeResource *theme;
} BlueprintResource;

typedef struct {
    Text text;
    size_t count;
    TextColorRun colors[];
} PreparedText;

typedef struct {
    uint64_t tooltip_delay;
    UiCollection *collection;
    union {
        const char *file_location;
        const PreparedText *styled_text;
    };
} PreparedNode;

struct UiPreparedBlueprint {
    UiBlueprint definition;
    BlueprintResource *resources;
    PreparedNode *nodes;
    size_t references;
    bool authoring;
    Image *error_image;
};

struct UiBlueprintRefs {
    UiPreparedBlueprint *prepared;
    uint32_t scope, first, first_name, ref_count;
    ObjectHandle handles[];
};

static bool exact_pixel(double value)
{
    return value >= 0 && value <= INT_MAX && value == floor(value);
}

static const char *prepare_image(const Image *image, const UiBlueprintResource *record, Image **result)
{
    if (!record->has_region) return image_clone(image, result);
    Rect box = record->region;
    if (!exact_pixel(box.x) || !exact_pixel(box.y) || !exact_pixel(box.width) || !exact_pixel(box.height))
        return "image region must have whole-pixel coordinates";
    return image_slice(image, (int)box.x, (int)box.y, (int)box.width, (int)box.height, result);
}

static const char *prepare_resources(UiPreparedBlueprint *prepared, UiAssets assets, const char *asset_root,
                                      char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    const UiBlueprint *def = &prepared->definition;
    if (!def->resource_count) return NULL;
    prepared->resources = calloc(def->resource_count, sizeof *prepared->resources);
    UiThemeResource **themes = calloc(def->string_count, sizeof *themes);
    if (!prepared->resources || !themes) {
        free(themes);
        return "out of memory preparing UI blueprint resources";
    }
    const char *failure = NULL;
    UiMediaCache cache = {.assets = assets};
    char theme_detail[UI_THEME_ASSET_ERROR_BYTES];
    for (uint32_t i = 0; i < def->resource_count && !failure; ++i) {
        const UiBlueprintResource *record = &def->resources[i];
        BlueprintResource *target = &prepared->resources[i];
        Text path = def->strings[record->path];
        if (prepared->authoring) {
            char *file = file_project_asset_path(asset_root, path);
            if (!file) continue;
            free(file);
        }
        switch (record->kind) {
        case UI_BLUEPRINT_IMAGE: {
            const Image *image;
            failure = ui_media_image(&cache, asset_root, path, &image);
            if (!failure) failure = prepare_image(image, record, &target->image);
            break;
        }
        case UI_BLUEPRINT_FONT: {
            const Font *font;
            failure = ui_media_font(&cache, asset_root, path, &font);
            if (!failure) failure = font_clone(font, &target->font);
            break;
        }
        case UI_BLUEPRINT_THEME:
            if (!themes[record->path])
                failure = ui_theme_load_cached_mode(&cache, asset_root, path, prepared->authoring,
                                                    &themes[record->path], theme_detail);
            if (!failure && themes[record->path]) {
                target->theme = themes[record->path];
                ui_theme_retain(target->theme);
            }
            break;
        }
        if (failure && prepared->authoring) failure = NULL;
        if (failure) {
            snprintf(detail, UI_BLUEPRINT_ERROR_BYTES, "%.*s: %s", (int)path.length, path.data, failure);
            failure = detail;
        }
    }
    for (uint32_t i = 0; i < def->string_count; ++i) ui_theme_release(themes[i]);
    ui_media_destroy(&cache);
    free(themes);
    if (!failure && !prepared->authoring) {
        for (uint32_t i = 0; i < def->patch_count; ++i) {
            const UiBlueprintPatch *patch = &def->patches[i];
            ImageView image = image_view(prepared->resources[patch->image].image);
            const uint16_t *r = patch->patch.source;
            if (r[0] + r[2] <= image.width && r[1] + r[3] <= image.height) continue;
            Text path = def->strings[def->resources[patch->image].path];
            snprintf(detail, UI_BLUEPRINT_ERROR_BYTES, "%.*s: UI skin ninepatch lies outside the image",
                     (int)path.length, path.data);
            return detail;
        }
    }
    if (!failure && prepared->authoring) {
        for (uint32_t i = 0; i < def->resource_count; ++i) {
            if (def->resources[i].kind == UI_BLUEPRINT_IMAGE && !prepared->resources[i].image)
                return ui_asset_error_image(&prepared->error_image);
        }
        for (uint32_t i = 0; i < def->patch_count; ++i) {
            const UiBlueprintPatch *patch = &def->patches[i];
            const Image *source = prepared->resources[patch->image].image;
            ImageView image = source ? image_view(source) : (ImageView){0};
            const uint16_t *r = patch->patch.source;
            if (r[0] + r[2] > image.width || r[1] + r[3] > image.height)
                return ui_asset_error_image(&prepared->error_image);
        }
    }
    return failure;
}

static const char *prepare_text(UiBlueprint *def, const UiBlueprintProperty *property, PreparedNode *plan)
{
    size_t count = property->as.list.count;
    if (!count) return NULL;
    const UiBlueprintTextRun *runs = property->as.list.runs;
    size_t bytes = 0;
    for (size_t i = 0; i < count; ++i) bytes += def->strings[runs[i].text].length;
    size_t storage = sizeof(PreparedText) + count * sizeof(TextColorRun);
    PreparedText *prepared = arena_alloc(&def->storage, storage + bytes);
    if (!prepared) return "out of memory preparing UI blueprint text";
    char *text = (char *)prepared + storage;
    prepared->text = (Text){text, bytes};
    prepared->count = 0;
    TextColorCursor cursor = {.last.inherited = true};
    for (size_t i = 0; i < count; ++i) {
        Text chunk = def->strings[runs[i].text];
        TextColorRun style = {.color = runs[i].color, .inherited = !runs[i].colored};
        bool changed;
        if (!text_color_run(&cursor, chunk, &style, &changed)) return "invalid UTF-8 preparing UI blueprint text";
        if (changed) prepared->colors[prepared->count++] = style;
        memcpy(text, chunk.data, chunk.length);
        text += chunk.length;
    }
    plan->styled_text = prepared;
    return NULL;
}

static const char *prepare_item_captions(const UiBlueprint *def, Text **labels, UiItemCaptions **captions)
{
    size_t bytes = 0;
    for (uint32_t i = 0; i < def->property_count; ++i) {
        const UiBlueprintProperty *property = &def->properties[i];
        if (property->id != UI_PROP_ITEMS || !property->as.list.count) continue;
        if (!*labels) {
            *labels = calloc(def->string_count, sizeof **labels);
            if (!*labels) return "out of memory indexing UI blueprint item captions";
        }
        for (uint32_t j = 0; j < property->as.list.count; ++j) {
            uint32_t text = property->as.list.items[j].text;
            if ((*labels)[text].data) continue;
            (*labels)[text] = def->strings[text];
            bytes += def->strings[text].length;
        }
    }
    if (!*labels) return NULL;
    // Each decoded string contributes at most once, bounded by the binary string section.
    UiItemCaptions *data = malloc(sizeof *data + bytes);
    if (!data) return "out of memory preparing UI blueprint item captions";
    data->references = 1;
    char *write = data->bytes;
    for (uint32_t i = 0; i < def->string_count; ++i) {
        Text *label = &(*labels)[i];
        if (label->length) {
            memcpy(write, label->data, label->length);
            label->data = write;
            write += label->length;
        } else label->data = NULL;
    }
    *captions = data;
    return NULL;
}

static const char *describe_node_failure(const UiBlueprint *def, uint32_t index, const char *failure,
                                         char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    Text kind = ui_control_names[def->nodes[index].kind];
    snprintf(detail, UI_BLUEPRINT_ERROR_BYTES, "node %u (%.*s): %s", index, (int)kind.length, kind.data, failure);
    return detail;
}

static const char *prepare_node_plans(UiPreparedBlueprint *prepared, const char *project_root, const Text *labels,
                                      UiItemCaptions *captions, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    UiBlueprint *def = &prepared->definition;
    prepared->nodes = calloc(def->node_count, sizeof *prepared->nodes);
    if (!prepared->nodes) return "out of memory preparing UI blueprint nodes";
    for (uint32_t i = 0; i < def->node_count; ++i) {
        const UiBlueprintNode *node = &def->nodes[i];
        PreparedNode *plan = &prepared->nodes[i];
        bool tooltip = def->topology[i].tooltip;
        if (!node->property_count && !tooltip && node->kind != UI_FILEDIALOG) continue;
        Value delay = tooltip ? ui_property_default(node->kind, UI_PROP_TOOLTIP_DELAY) : (Value){0};
        Text location = text_from_cstr(".");
        const UiBlueprintProperty *items = NULL, *item_size = NULL, *multiple = NULL, *virtualized = NULL;
        for (uint32_t j = 0; j < node->property_count; ++j) {
            const UiBlueprintProperty *property = &def->properties[node->first_property + j];
            if (property->id == UI_PROP_TOOLTIP_DELAY) {
                delay = property->as.value;
                tooltip = true;
            }
            if (property->id == UI_PROP_LOCATION) location = def->strings[property->as.index];
            if (property->id == UI_PROP_TEXT_RUNS) {
                const char *failure = prepare_text(def, property, plan);
                if (failure) return failure;
            }
            if (property->id == UI_PROP_ITEMS) items = property;
            if (property->id == UI_PROP_ITEM_SIZE) item_size = property;
            if (property->id == UI_PROP_MULTIPLE) multiple = property;
            if (property->id == UI_PROP_VIRTUALIZED) virtualized = property;
        }
        if (items && items->as.list.count) {
            Vec2 size = (item_size ? item_size->as.value : ui_property_default(node->kind, UI_PROP_ITEM_SIZE)).as.vec2;
            bool multiselect = (multiple ? multiple->as.value : ui_property_default(node->kind, UI_PROP_MULTIPLE)).as.boolean;
            bool recycle = !virtualized || virtualized->as.value.as.boolean;
            const char *failure = ui_prepare_items(node->kind, items->as.list.items, items->as.list.count,
                                                    labels, captions, size, multiselect, recycle, &plan->collection);
            if (failure) return describe_node_failure(def, i, failure, detail);
        }
        if (tooltip && !game_clock_duration(delay.as.decimal, &plan->tooltip_delay))
            return "tooltip delay must be finite, nonnegative and representable";
        if (node->kind == UI_FILEDIALOG) {
            char *path;
            const char *failure = ui_prepare_file_dialog_location(project_root, location, &path);
            if (failure) return failure;
            size_t size = strlen(path) + 1;
            char *copy = arena_alloc(&def->storage, size);
            if (copy) memcpy(copy, path, size);
            free(path);
            if (!copy) return "out of memory preparing the file dialog location";
            plan->file_location = copy;
        }
    }
    return NULL;
}

static const char *prepare_nodes(UiPreparedBlueprint *prepared, const char *project_root,
                                 char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    Text *labels = NULL;
    UiItemCaptions *captions = NULL;
    const char *failure = prepare_item_captions(&prepared->definition, &labels, &captions);
    if (!failure) failure = prepare_node_plans(prepared, project_root, labels, captions, detail);
    free(labels);
    ui_release_item_captions(captions);
    return failure;
}

static const char *finish_preparation(UiPreparedBlueprint *prepared, UiAssets assets, const char *asset_root,
                                       const char *failure, UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    prepared->references = 1;
    if (!failure) failure = prepare_nodes(prepared, assets.vfs->root, detail);
    if (!failure) failure = prepare_resources(prepared, assets, asset_root ? asset_root : assets.vfs->root, detail);
    if (failure) {
        ui_blueprint_release(prepared);
        return failure;
    }
    *result = prepared;
    return NULL;
}

const char *ui_blueprint_prepare(UiAssets assets, Text path, UiPreparedBlueprint **result,
                                 char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    UiPreparedBlueprint *prepared = calloc(1, sizeof *prepared);
    if (!prepared) return "out of memory preparing UI blueprint";
    char *asset_root = NULL;
    FileBytes bytes = {0};
    const char *failure = ui_asset_read_definition(assets.vfs, assets.vfs->root, path, UI_BLUEPRINT_SIZE_LIMIT, &bytes, &asset_root);
    if (!failure) failure = ui_blueprint_decode_runtime(&bytes, &prepared->definition);
    free(bytes.data);
    failure = finish_preparation(prepared, assets, asset_root, failure, result, detail);
    free(asset_root);
    return failure;
}

const char *ui_blueprint_prepare_bytes(UiAssets assets, const FileBytes *bytes,
                                       UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    return ui_blueprint_prepare_draft(assets, bytes, false, result, detail);
}

const char *ui_blueprint_prepare_draft(UiAssets assets, const FileBytes *bytes, bool authoring,
                                       UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    UiPreparedBlueprint *prepared = calloc(1, sizeof *prepared);
    if (!prepared) return "out of memory preparing UI blueprint";
    prepared->authoring = authoring;
    const char *failure = ui_blueprint_decode_runtime(bytes, &prepared->definition);
    return finish_preparation(prepared, assets, NULL, failure, result, detail);
}

void ui_blueprint_release(UiPreparedBlueprint *prepared)
{
    if (!prepared || --prepared->references) return;
    for (uint32_t i = 0; prepared->resources && i < prepared->definition.resource_count; ++i) {
        BlueprintResource resource = prepared->resources[i];
        switch (prepared->definition.resources[i].kind) {
        case UI_BLUEPRINT_IMAGE: image_destroy(resource.image); break;
        case UI_BLUEPRINT_FONT: font_destroy(resource.font); break;
        case UI_BLUEPRINT_THEME: ui_theme_release(resource.theme); break;
        }
    }
    free(prepared->resources);
    image_destroy(prepared->error_image);
    for (uint32_t i = 0; prepared->nodes && i < prepared->definition.node_count; ++i)
        ui_free_collection(prepared->nodes[i].collection);
    free(prepared->nodes);
    ui_blueprint_destroy(&prepared->definition);
    free(prepared);
}

void ui_blueprint_retain(UiPreparedBlueprint *prepared)
{
    if (prepared) ++prepared->references;
}

void ui_blueprint_free_refs(UiBlueprintRefs *refs)
{
    if (!refs) return;
    ui_blueprint_release(refs->prepared);
    free(refs);
}

bool ui_blueprint_node_ref(const UiNode *node, Text name, ObjectHandle *handle)
{
    const UiBlueprintRefs *refs = node->node_overrides ? node->node_overrides->blueprint_refs : NULL;
    if (!refs) return false;
    const UiBlueprint *def = &refs->prepared->definition;
    const UiBlueprintReference *ref = ui_blueprint_reference(def, refs->scope, name);
    if (!ref) return false;
    *handle = refs->handles[ref - def->refs - refs->first];
    return true;
}

bool ui_blueprint_node_named(const UiNode *node, Text name, ObjectHandle *handle, bool *ambiguous)
{
    *ambiguous = false;
    const UiBlueprintRefs *refs = node->node_overrides ? node->node_overrides->blueprint_refs : NULL;
    if (!refs) return false;
    const UiBlueprint *def = &refs->prepared->definition;
    const UiBlueprintReference *named = ui_blueprint_named_node(def, refs->scope, name, ambiguous);
    if (!named) return false;
    *handle = refs->handles[refs->ref_count + (named - def->names) - refs->first_name];
    return true;
}

typedef struct {
    UiPreparedBlueprint *prepared;
    const UiBlueprintNode *node;
    const PreparedNode *plan;
    bool item_template;
    const UiBlueprintProperty *by_id[UI_PROPERTY_COUNT];
} NodeProperties;

static Value property_value(const NodeProperties *properties, UiPropertyId id)
{
    const UiBlueprintProperty *property = properties->by_id[id];
    return property ? property->as.value : ui_property_default(properties->node->kind, id);
}

static Text property_text(const NodeProperties *properties, UiPropertyId id, Text fallback)
{
    const UiBlueprintProperty *property = properties->by_id[id];
    return property ? properties->prepared->definition.strings[property->as.index] : fallback;
}

static const char *node_layout(const NodeProperties *properties, UiStyle *style, UiLayoutOptions *layout, unsigned *fields)
{
    UiKind kind = properties->node->kind;
    *style = ui_default_style(kind);
    *layout = ui_default_layout_options();
    *fields = 0;
    if (properties->by_id[UI_PROP_RANGE_AXIS]) {
        bool vertical = property_value(properties, UI_PROP_RANGE_AXIS).as.enumeration.integer == UI_AXIS_VERTICAL;
        if (ui_range_kind(kind)) {
            double along = fmax(style->minimum.x, style->minimum.y);
            double across = fmin(style->minimum.x, style->minimum.y);
            style->minimum = vertical ? (Vec2){across, along} : (Vec2){along, across};
        } else if (kind == UI_SEPARATOR && vertical) {
            style->horizontal = UI_START;
            style->vertical = UI_STRETCH;
        }
    }
    for (unsigned i = 0; i <= UI_PROP_STYLE_LAST; ++i) {
        const UiBlueprintProperty *property = properties->by_id[i];
        if (!property) continue;
        const char *failure = ui_style_property(kind, property->id, property->as.value, style, layout, fields);
        if (failure) return failure;
    }
    if (properties->by_id[UI_PROP_LAYOUT_AXIS])
        layout->axis = (UiAxis)property_value(properties, UI_PROP_LAYOUT_AXIS).as.enumeration.integer;
    if (properties->by_id[UI_PROP_RATIO]) layout->ratio = property_value(properties, UI_PROP_RATIO).as.decimal;
    if (properties->by_id[UI_PROP_SPLIT]) layout->split = property_value(properties, UI_PROP_SPLIT).as.decimal;
    return NULL;
}

static const char *apply_typography(const NodeProperties *properties, UiNode *node)
{
    const UiBlueprintProperty *font = properties->by_id[UI_PROP_FONT];
    const char *failure = font ? ui_set_font(node, properties->prepared->resources[font->as.index].font) : NULL;
    if (failure) return failure;
    bool has_align = properties->by_id[UI_PROP_TEXT_ALIGN] != NULL;
    if (has_align || properties->by_id[UI_PROP_TEXT_WRAP] || properties->by_id[UI_PROP_LETTER_SPACING] ||
        properties->by_id[UI_PROP_LINE_SPACING] || properties->by_id[UI_PROP_DIRECTION]) {
        TextLayoutOptions options = ui_text_style(node);
        unsigned fields = 0;
        if (has_align) {
            options.align = (TextAlign)property_value(properties, UI_PROP_TEXT_ALIGN).as.enumeration.integer;
            fields |= UI_TEXT_ALIGN;
        }
        if (properties->by_id[UI_PROP_TEXT_WRAP]) {
            options.wrap = property_value(properties, UI_PROP_TEXT_WRAP).as.decimal;
            fields |= UI_TEXT_WRAP;
        }
        if (properties->by_id[UI_PROP_LETTER_SPACING]) {
            options.spacing = property_value(properties, UI_PROP_LETTER_SPACING).as.decimal;
            fields |= UI_TEXT_SPACING;
        }
        if (properties->by_id[UI_PROP_LINE_SPACING]) {
            options.line_spacing = property_value(properties, UI_PROP_LINE_SPACING).as.decimal;
            fields |= UI_TEXT_LINE_SPACING;
        }
        if (properties->by_id[UI_PROP_DIRECTION]) {
            options.direction = (TextDirection)property_value(properties, UI_PROP_DIRECTION).as.enumeration.integer;
            fields |= UI_TEXT_DIRECTION;
        }
        ui_set_text_layout(node, options, fields);
    }
    return NULL;
}

static const char *apply_appearance(const NodeProperties *properties, UiNode *node)
{
    const UiPreparedBlueprint *prepared = properties->prepared;
    const UiBlueprintProperty *theme = properties->by_id[UI_PROP_THEME];
    if (theme) ui_set_theme_resource(node, prepared->resources[theme->as.index].theme);
    const UiBlueprintProperty *variation = properties->by_id[UI_PROP_VARIATION];
    if (variation) {
        const char *failure = ui_set_variation(node, prepared->definition.strings[variation->as.index]);
        if (failure) return failure;
    }
    const UiBlueprintProperty *tint = properties->by_id[UI_PROP_TINT], *background = properties->by_id[UI_PROP_BACKGROUND];
    if (tint || background)
        ui_set_paint(node, tint ? &tint->as.value.as.color : NULL, background ? &background->as.value.as.color : NULL);
    static const UiPropertyId images[UI_SKIN_COUNT] = {
        UI_PROP_IMAGE, UI_PROP_HOVER_IMAGE, UI_PROP_PRESSED_IMAGE, UI_PROP_DISABLED_IMAGE, UI_PROP_FOCUSED_IMAGE,
    };
    UiSkinSpec skin = {0};
    bool has_skin = false;
    bool error_normal = false;
    for (size_t i = 0; i < UI_SKIN_COUNT; ++i) {
        const UiBlueprintProperty *image = properties->by_id[images[i]];
        if (!image) continue;
        skin.images[i] = prepared->resources[image->as.index].image;
        if (!skin.images[i] && prepared->error_image) {
            skin.images[i] = prepared->error_image;
            if (i == UI_NORMAL) error_normal = true;
        }
        has_skin = true;
    }
    const UiBlueprintProperty *patch = properties->by_id[UI_PROP_PATCH];
    if (patch) {
        const UiBlueprintPatch *record = &prepared->definition.patches[patch->as.index];
        skin.patch = &record->patch;
        skin.images[UI_NORMAL] = prepared->resources[record->image].image;
        if (prepared->error_image) {
            ImageView image = skin.images[UI_NORMAL] ? image_view(skin.images[UI_NORMAL]) : (ImageView){0};
            const uint16_t *r = record->patch.source;
            if (!skin.images[UI_NORMAL] || r[0] + r[2] > image.width || r[1] + r[3] > image.height) {
                skin.patch = NULL;
                skin.images[UI_NORMAL] = prepared->error_image;
                error_normal = true;
            }
        }
        has_skin = true;
    }
    const char *failure = has_skin ? ui_set_skin(node, &skin) : NULL;
    if (!failure && error_normal && node->kind != UI_NINEPATCH) failure = ui_set_image_mode(node, UI_IMAGE_STRETCH);
    else if (!failure && properties->by_id[UI_PROP_IMAGE_MODE])
        failure = ui_set_image_mode(node, (UiImageMode)property_value(properties, UI_PROP_IMAGE_MODE).as.enumeration.integer);
    return failure ? failure : apply_typography(properties, node);
}

static const char *apply_range(const NodeProperties *properties, UiNode *node)
{
    UiKind kind = properties->node->kind;
    const char *failure = NULL;
    if (ui_range_kind(kind)) {
        double minimum = properties->by_id[UI_PROP_RANGE_MINIMUM] ? property_value(properties, UI_PROP_RANGE_MINIMUM).as.decimal : 0;
        double maximum = properties->by_id[UI_PROP_RANGE_MAXIMUM] ? property_value(properties, UI_PROP_RANGE_MAXIMUM).as.decimal : 1;
        UiRange range = ui_default_range(kind, minimum, maximum);
        if (properties->by_id[UI_PROP_RANGE_VALUE]) range.value = property_value(properties, UI_PROP_RANGE_VALUE).as.decimal;
        if (properties->by_id[UI_PROP_RANGE_STEP]) range.step = property_value(properties, UI_PROP_RANGE_STEP).as.decimal;
        failure = ui_set_range(node, range);
    }
    if (!failure && (properties->by_id[UI_PROP_RANGE_AXIS] || properties->by_id[UI_PROP_RANGE_REVERSED] ||
                     properties->by_id[UI_PROP_PAGE_SIZE] || properties->by_id[UI_PROP_SCROLLBAR_ARROWS])) {
        UiRangeStyle style = ui_range_style(node);
        if (properties->by_id[UI_PROP_RANGE_AXIS])
            style.axis = (UiAxis)property_value(properties, UI_PROP_RANGE_AXIS).as.enumeration.integer;
        if (properties->by_id[UI_PROP_RANGE_REVERSED]) style.reversed = property_value(properties, UI_PROP_RANGE_REVERSED).as.boolean;
        if (properties->by_id[UI_PROP_PAGE_SIZE]) style.page = property_value(properties, UI_PROP_PAGE_SIZE).as.decimal;
        if (properties->by_id[UI_PROP_SCROLLBAR_ARROWS])
            style.arrows = property_value(properties, UI_PROP_SCROLLBAR_ARROWS).as.boolean;
        failure = ui_set_range_style(node, style);
    }
    return failure;
}

static const char *apply_choices(const NodeProperties *properties, UiNode *node)
{
    const UiBlueprintProperty *choices = properties->by_id[UI_PROP_CHOICES];
    bool dropdown = property_value(properties, UI_PROP_DROPDOWN).as.boolean;
    if (!choices) return properties->by_id[UI_PROP_SELECTED] || dropdown ? "selection and dropdown require choices" : NULL;
    size_t count = choices->as.list.count;
    Text captions[UI_CHOICE_LIMIT];
    for (size_t i = 0; i < count; ++i)
        captions[i] = properties->prepared->definition.strings[choices->as.list.choices[i]];
    int64_t selected = -1;
    if (properties->node->kind != UI_MENUBUTTON &&
        !value_as_integer(property_value(properties, UI_PROP_SELECTED), &selected))
        return "invalid UI selection";
    const char *failure = ui_set_options(node, captions, count, selected);
    if (!failure && dropdown) failure = ui_enable_dropdown(node);
    return failure;
}

static const char *apply_items(const NodeProperties *properties, UiNode *node)
{
    const PreparedNode *plan = properties->plan;
    if (plan->collection) return ui_set_prepared_items(node, plan->collection);
    if (!properties->item_template && !properties->by_id[UI_PROP_ITEMS] &&
        !properties->by_id[UI_PROP_ITEM_SIZE] && !properties->by_id[UI_PROP_MULTIPLE] &&
        !properties->by_id[UI_PROP_VIRTUALIZED]) return NULL;
    return ui_set_items_mode(node, NULL, 0, property_value(properties, UI_PROP_ITEM_SIZE).as.vec2,
                             property_value(properties, UI_PROP_MULTIPLE).as.boolean,
                             property_value(properties, UI_PROP_VIRTUALIZED).as.boolean);
}

static const char *apply_behavior(const NodeProperties *properties, UiNode *node)
{
    const char *failure = apply_range(properties, node);
    if (!failure && (properties->by_id[UI_PROP_TOGGLE_GROUP] || properties->by_id[UI_PROP_TOGGLE])) {
        bool enabled = ui_boolean_kind(properties->node->kind) || property_value(properties, UI_PROP_TOGGLE).as.boolean;
        failure = ui_configure_toggle(node, enabled, property_text(properties, UI_PROP_TOGGLE_GROUP, (Text){0}));
    }
    if (!failure && properties->by_id[UI_PROP_CHECKED])
        failure = ui_set_checked(node, property_value(properties, UI_PROP_CHECKED).as.boolean);
    if (!failure && properties->by_id[UI_PROP_COLOR])
        failure = ui_set_color(node, property_value(properties, UI_PROP_COLOR).as.color);
    if (!failure) failure = apply_choices(properties, node);
    if (!failure) failure = apply_items(properties, node);
    if (!failure && (properties->by_id[UI_PROP_MODAL] || properties->by_id[UI_PROP_DISMISS_OUTSIDE])) {
        bool modal = properties->by_id[UI_PROP_MODAL] ? property_value(properties, UI_PROP_MODAL).as.boolean : ui_overlay_modal(node);
        bool dismiss = properties->by_id[UI_PROP_DISMISS_OUTSIDE] ?
                       property_value(properties, UI_PROP_DISMISS_OUTSIDE).as.boolean : ui_overlay_dismiss_outside(node);
        failure = ui_configure_overlay(node, modal, dismiss);
    }
    if (!failure && properties->by_id[UI_PROP_RESIZABLE])
        ui_set_window_resizable(node, property_value(properties, UI_PROP_RESIZABLE).as.boolean);
    if (!failure && properties->by_id[UI_PROP_EXPANDED])
        ui_set_expanded(node, property_value(properties, UI_PROP_EXPANDED).as.boolean);
    if (!failure && properties->by_id[UI_PROP_STRETCH] && property_value(properties, UI_PROP_STRETCH).as.boolean) {
        if (!ui_make_node_overrides(node)) failure = "out of memory configuring canvas stretch";
        else node->node_overrides->authored_canvas_stretch = true;
    }
    return failure;
}

static const char *make_node(const NodeProperties *properties, UiBlueprintInstanceContext context, Value *handle)
{
    UiKind kind = properties->node->kind;
    UiStyle style;
    UiLayoutOptions layout;
    unsigned fields;
    const char *failure = node_layout(properties, &style, &layout, &fields);
    if (failure) return failure;

    UiNode *node;
    Text name = property_text(properties, UI_PROP_NAME, (Text){0});
    bool directories = property_value(properties, UI_PROP_DIRECTORIES).as.boolean;
    Text caption = property_text(properties, UI_PROP_TEXT, ui_default_title(kind, name, directories));
    caption = property_text(properties, UI_PROP_TITLE, caption);
    const PreparedText *styled = kind == UI_LABEL ? properties->plan->styled_text : NULL;
    if (styled) caption = styled->text;
    if (kind == UI_FILEDIALOG) {
        UiFileDialogOptions options = {
            .prepared_location = properties->plan->file_location,
            .directories = directories, .extension = property_text(properties, UI_PROP_EXTENSION, (Text){0}),
            .title = caption, .size = style.size, .has_size = (fields & UI_STYLE_SIZE) != 0, .name = name,
        };
        failure = ui_make_file_dialog(context.heap, context.frame, context.site, options, handle);
        if (failure) return failure;
        node = heap_ui_node(context.heap, handle->as.object.handle);
        failure = ui_configure_layout(node, style, fields, layout);
    } else {
        failure = ui_create(kind, name, caption, style, fields, &node);
        if (failure) return failure;
        if (styled && styled->count) {
            size_t size = styled->count * sizeof *styled->colors;
            TextColorRun *colors = malloc(size);
            if (!colors) failure = "out of memory instantiating UI blueprint text";
            else {
                memcpy(colors, styled->colors, size);
                failure = ui_set_styled_text(node, ui_text(node), colors, styled->count);
                if (failure) free(colors);
            }
        }
        if (!failure && (properties->by_id[UI_PROP_MAXIMUM] || properties->by_id[UI_PROP_WEIGHT] ||
            properties->by_id[UI_PROP_LAYOUT_AXIS] || properties->by_id[UI_PROP_RATIO] || properties->by_id[UI_PROP_SPLIT]))
            failure = ui_configure_layout(node, style, fields, layout);
    }
    if (!failure) failure = apply_appearance(properties, node);
    if (!failure) failure = apply_behavior(properties, node);
    if (!failure && kind != UI_FILEDIALOG) {
        HeapStatus status = heap_make_ui(context.heap, node, context.frame, context.site, handle);
        if (status != HEAP_OK) failure = heap_status_message(status);
    }
    if (failure) {
        if (kind == UI_FILEDIALOG) heap_free(context.heap, *handle);
        else ui_destroy(node);
    }
    return failure;
}

static const char *store_refs(UiPreparedBlueprint *prepared, Heap *heap, uint32_t root, const Value *handles)
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = prepared->definition.topology[root].end;
    uint32_t first = ui_blueprint_scope_begin(def, root);
    uint32_t after = ui_blueprint_scope_begin(def, end);
    uint32_t first_name = ui_blueprint_names_begin(def, root);
    uint32_t after_names = ui_blueprint_names_begin(def, end);
    while (first < after || first_name < after_names) {
        uint32_t ref_scope = first < after ? def->refs[first].scope : UI_BLUEPRINT_NONE;
        uint32_t name_scope = first_name < after_names ? def->names[first_name].scope : UI_BLUEPRINT_NONE;
        uint32_t scope = ref_scope < name_scope ? ref_scope : name_scope;
        uint32_t next = first, next_name = first_name;
        while (next < after && def->refs[next].scope == scope) ++next;
        while (next_name < after_names && def->names[next_name].scope == scope) ++next_name;
        Value owner = handles[scope - root];
        if (owner.kind == VALUE_UI_NODE) {
            UiNode *node = heap_ui_node(heap, owner.as.object.handle);
            if (!ui_make_node_overrides(node)) return "out of memory creating UI blueprint references";
            uint32_t ref_count = next - first;
            uint32_t count = ref_count + next_name - first_name;
            UiBlueprintRefs *refs = malloc(sizeof *refs + count * sizeof *refs->handles);
            if (!refs) return "out of memory creating UI blueprint references";
            refs->prepared = prepared;
            refs->scope = scope;
            refs->first = first;
            refs->first_name = first_name;
            refs->ref_count = ref_count;
            ui_blueprint_retain(prepared);
            for (uint32_t i = first; i < next; ++i)
                refs->handles[i - first] = handles[def->refs[i].node - root].as.object.handle;
            for (uint32_t i = first_name; i < next_name; ++i)
                refs->handles[ref_count + i - first_name] = handles[def->names[i].node - root].as.object.handle;
            node->node_overrides->blueprint_refs = refs;
        }
        first = next;
        first_name = next_name;
    }
    return NULL;
}

static uint32_t find_caption(const UiPreparedBlueprint *prepared, uint32_t root, Text name)
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = prepared->definition.topology[root].end;
    for (uint32_t i = root; i < end;) {
        const UiBlueprintNode *node = &def->nodes[i];
        if (i != root && node->relation == UI_BLUEPRINT_ITEM_TEMPLATE) {
            i = prepared->definition.topology[i].end;
            continue;
        }
        for (uint32_t j = 0; j < node->property_count; ++j) {
            const UiBlueprintProperty *property = &def->properties[node->first_property + j];
            if (property->id == UI_PROP_NAME && text_equal(def->strings[property->as.index], name))
                return node->kind == UI_LABEL ? i : UI_BLUEPRINT_NONE;
        }
        ++i;
    }
    return UI_BLUEPRINT_NONE;
}

static const char *install_row_template(UiNode *view, UiPreparedBlueprint *prepared, uint32_t root,
                                        Value binder, Text caption, bool implicit_caption)
{
    if (ui_overlay_kind(prepared->definition.nodes[root].kind)) return "a blueprint row must have an inline root";
    uint32_t label = caption.length ? find_caption(prepared, root, caption) : UI_BLUEPRINT_NONE;
    if (caption.length && label == UI_BLUEPRINT_NONE) {
        if (!implicit_caption) return "row blueprint must contain the named caption label";
        caption = (Text){0};
    }
    UiItemTemplate template = {
        .factory = {.kind = VALUE_NIL}, .binder = binder, .caption = caption,
        .blueprint = prepared, .blueprint_root = root, .blueprint_caption = label,
    };
    return ui_install_item_template(view, &template);
}

const char *ui_use_blueprint_item_template(UiNode *view, UiPreparedBlueprint *prepared,
                                           Value binder, Text caption)
{
    return install_row_template(view, prepared, 0, binder, caption, false);
}

static const char *activate_tabs(const UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context,
                                 const Value *handles, uint32_t root, uint32_t *index)
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = prepared->definition.topology[root].end;
    for (*index = root; *index < end; ++*index) {
        Value handle = handles[*index - root];
        if (handle.kind != VALUE_UI_NODE) continue;
        const UiBlueprintNode *record = &def->nodes[*index];
        if (record->kind != UI_TABPANEL) continue;
        for (uint32_t i = 0; i < record->property_count; ++i) {
            const UiBlueprintProperty *property = &def->properties[record->first_property + i];
            if (property->id == UI_PROP_ACTIVE_TAB) {
                UiNode *node = heap_ui_node(context.heap, handle.as.object.handle);
                const char *failure = ui_select_tab(node, property->as.value.as.integer);
                if (failure) return failure;
                break;
            }
        }
    }
    return NULL;
}

static const char *instantiate_tree(UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context, uint32_t root,
                                    uint32_t row_caption, Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    const UiBlueprint *def = &prepared->definition;
    uint32_t end = def->topology[root].end;
    Value *handles = calloc(end - root, sizeof *handles);
    if (!handles) return "out of memory allocating UI blueprint instance handles";
    const char *failure = NULL;
    uint32_t index = root;
    while (index < end) {
        const UiBlueprintNode *record = &def->nodes[index];
        const PreparedNode *plan = &prepared->nodes[index];
        const UiBlueprintTopology *topology = &def->topology[index];
        if (index != root && record->relation == UI_BLUEPRINT_ITEM_TEMPLATE) {
            index = topology->end;
            continue;
        }
        NodeProperties properties = {.prepared = prepared, .node = record, .plan = plan, .item_template = topology->item_template != 0};
        for (uint32_t j = 0; j < record->property_count; ++j) {
            const UiBlueprintProperty *property = &def->properties[record->first_property + j];
            properties.by_id[property->id] = property;
        }
        Value node;
        failure = make_node(&properties, context, &node);
        if (failure) break;
        if (topology->item_template) {
            UiNode *view = heap_ui_node(context.heap, node.as.object.handle);
            failure = install_row_template(view, prepared, topology->item_template, (Value){.kind = VALUE_NIL},
                                           text_from_cstr("caption"), true);
        }
        HeapStatus status = !failure && topology->children ? heap_ui_reserve(context.heap, node, topology->children) : HEAP_OK;
        if (!failure && status == HEAP_OK && index != root) {
            Value parent = handles[record->parent - root];
            status = record->relation == UI_BLUEPRINT_TOOLTIP ?
                     heap_ui_set_tooltip(context.heap, parent, node, prepared->nodes[record->parent].tooltip_delay) :
                     heap_ui_add(context.heap, parent, node, false);
        }
        if (failure || status != HEAP_OK) {
            heap_free(context.heap, node);
            if (!failure) failure = heap_status_message(status);
            break;
        }
        handles[index - root] = index == root ? node : heap_borrow(node);
        ++index;
    }
    if (!failure) failure = activate_tabs(prepared, context, handles, root, &index);
    if (!failure) {
        UiNode *node = heap_ui_node(context.heap, handles[0].as.object.handle);
        failure = store_refs(prepared, context.heap, root, handles);
        if (!failure && row_caption != UI_BLUEPRINT_NONE) {
            if (!ui_make_node_overrides(node)) failure = "out of memory storing blueprint row caption";
            else node->node_overrides->binding_caption = heap_ui_node(context.heap, handles[row_caption - root].as.object.handle);
        }
    }
    if (failure) {
        if (handles[0].kind == VALUE_UI_NODE) heap_free(context.heap, handles[0]);
        if (index < end) failure = describe_node_failure(def, index, failure, detail);
    } else {
        *result = handles[0];
    }
    free(handles);
    return failure;
}

const char *ui_blueprint_instantiate(UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context,
                                     Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    return instantiate_tree(prepared, context, 0, UI_BLUEPRINT_NONE, result, detail);
}

const char *ui_blueprint_create_row(const UiItemTemplate *template, UiBlueprintInstanceContext context,
                                    Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES])
{
    return instantiate_tree(template->blueprint, context, template->blueprint_root, template->blueprint_caption, result, detail);
}
