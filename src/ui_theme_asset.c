#include "ui_theme_asset.h"
#include "binary.h"
#include "heap.h"
#include "ui_internal.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum { THEME_HEADER = 20, THEME_VERSION = 1, THEME_EXTENDED_STYLE_VERSION = 2 };
static const uint8_t magic[] = {'B', 'L', 'I', 'T', 'U', 'T', 0, 0};

#define COLOR(name) {#name, sizeof #name - 1}
const Text ui_theme_color_names[UI_COLOR_COUNT] = {
    COLOR(text), COLOR(surface), COLOR(hover), COLOR(pressed), COLOR(disabled), COLOR(accent), COLOR(focus),
    COLOR(background),
};
#undef COLOR

typedef struct {
    const FileBytes *input;
    size_t offset, paint_count;
    unsigned version;
    FileBytes output;
    const char *error;
} ThemeCodec;

bool ui_theme_path(Text path)
{
    const char extension[] = ".uitheme";
    size_t length = sizeof extension - 1;
    return path.length > length && memcmp(path.data + path.length - length, extension, length) == 0;
}

bool ui_theme_image_region(Rect region)
{
    double values[] = {region.x, region.y, region.width, region.height};
    for (size_t i = 0; i < sizeof values / sizeof *values; ++i) {
        if (!isfinite(values[i]) || values[i] < 0 || values[i] > INT_MAX || floor(values[i]) != values[i]) return false;
    }
    return region.width > 0 && region.height > 0;
}

int ui_theme_rule_order(const void *left, const void *right)
{
    const UiThemeRuleRecord *first = left, *second = right;
    int order = (int)first->control - second->control;
    if (order) return order;
    size_t length = first->variation.length < second->variation.length ? first->variation.length : second->variation.length;
    order = length ? memcmp(first->variation.data, second->variation.data, length) : 0;
    return order ? order : (first->variation.length > second->variation.length) -
                           (first->variation.length < second->variation.length);
}

int ui_theme_paint_order(const void *left, const void *right)
{
    const UiThemePaintRecord *first = left, *second = right;
    int order = (int)first->part - second->part;
    return order ? order : (int)first->state - second->state;
}

static bool invalid(ThemeCodec *codec, const char *error)
{
    if (!codec->error) codec->error = error;
    return false;
}

static bool append(ThemeCodec *codec, const void *data, size_t length)
{
    FileBytes *file = &codec->output;
    if (length > UI_THEME_FILE_LIMIT - file->count) return invalid(codec, "UI theme exceeds its file size limit");
    if (!length) return true;
    if (!reserve(&file->data, &file->capacity, file->count + length, 1))
        return invalid(codec, "out of memory encoding UI theme");
    memcpy(file->data + file->count, data, length);
    file->count += length;
    return true;
}

static const uint8_t *consume(ThemeCodec *codec, size_t length)
{
    if (length > codec->input->count - codec->offset) {
        invalid(codec, "truncated UI theme section");
        return NULL;
    }
    const uint8_t *data = codec->input->data + codec->offset;
    codec->offset += length;
    return data;
}

static bool word(ThemeCodec *codec, unsigned width, uint64_t *value)
{
    if (codec->input) {
        const uint8_t *data = consume(codec, width);
        if (!data) return false;
        *value = binary_load_word(data, width, true);
        return true;
    }
    uint8_t data[8];
    binary_store_word(data, width, true, *value);
    return append(codec, data, width);
}

static bool byte(ThemeCodec *codec, uint8_t *value)
{
    uint64_t number = *value;
    if (!word(codec, 1, &number)) return false;
    *value = (uint8_t)number;
    return true;
}

static bool count(ThemeCodec *codec, uint32_t *value)
{
    if (codec->input)
        return binary_load_var_u32(codec->input->data, codec->input->count, &codec->offset, value) ||
               invalid(codec, "invalid UI theme index or length");
    uint8_t data[5];
    size_t length = binary_store_var_u32(data, *value);
    return append(codec, data, length);
}

static bool real(ThemeCodec *codec, double *value)
{
    uint64_t bits;
    memcpy(&bits, value, sizeof bits);
    if (!word(codec, 8, &bits)) return false;
    if (codec->input) memcpy(value, &bits, sizeof bits);
    return isfinite(*value) || invalid(codec, "UI theme numbers must be finite");
}

static bool vector(ThemeCodec *codec, Vec2 *value)
{
    return real(codec, &value->x) && real(codec, &value->y);
}

static bool insets(ThemeCodec *codec, UiInsets *value)
{
    return real(codec, &value->left) && real(codec, &value->top) &&
           real(codec, &value->right) && real(codec, &value->bottom);
}

static bool text(ThemeCodec *codec, Text *value, size_t limit, bool path)
{
    if (value->length > limit) return invalid(codec, "UI theme string exceeds its length limit");
    uint32_t size = (uint32_t)value->length;
    if (!count(codec, &size)) return false;
    if (size > limit) return invalid(codec, "UI theme string exceeds its length limit");
    if (codec->input) {
        const uint8_t *range = consume(codec, size);
        if (!range) return false;
        *value = (Text){(const char *)range, size};
    }
    if (path && size && !archive_path_valid(*value)) return invalid(codec, "invalid project-relative UI theme resource");
    for (size_t i = 0; !path && i < size;) {
        size_t width = utf8_width(value->data + i, size - i);
        if (!width || !value->data[i]) return invalid(codec, "invalid UTF-8 UI theme variation");
        i += width;
    }
    return codec->input || append(codec, value->data, size);
}

static bool member(ThemeCodec *codec, int *value, int limit)
{
    uint8_t number = (uint8_t)*value;
    if ((!codec->input && (*value < 0 || *value >= limit)) || !byte(codec, &number) || number >= limit)
        return invalid(codec, "invalid UI theme alignment or text direction");
    *value = number;
    return true;
}

static bool color(ThemeCodec *codec, uint32_t *value);

static bool style_fields(ThemeCodec *codec, UiThemeStyle *style)
{
    uint64_t fields = style->fields;
    unsigned width = codec->version == THEME_VERSION ? 1 : 2;
    if (!word(codec, width, &fields) || (fields & ~(uint64_t)UI_STYLE_FIELDS))
        return invalid(codec, "invalid UI theme style fields");
    style->fields = (unsigned)fields;
    UiStyle *value = &style->style;
    int horizontal = value->horizontal, vertical = value->vertical;
    int child_horizontal = value->child_horizontal, child_vertical = value->child_vertical;
    int text_valign = value->text_valign;
    if (((fields & UI_STYLE_SIZE) && !vector(codec, &value->size)) ||
        ((fields & UI_STYLE_MINIMUM) && !vector(codec, &value->minimum)) ||
        ((fields & UI_STYLE_PADDING) && !insets(codec, &value->padding)) ||
        ((fields & UI_STYLE_MARGIN) && !insets(codec, &value->margin)) ||
        ((fields & UI_STYLE_SPACING) && !real(codec, &value->spacing)) ||
        ((fields & UI_STYLE_HORIZONTAL) && !member(codec, &horizontal, UI_ALIGN_COUNT)) ||
        ((fields & UI_STYLE_VERTICAL) && !member(codec, &vertical, UI_ALIGN_COUNT)) ||
        ((fields & UI_STYLE_FONT_SIZE) && !real(codec, &value->font_size)) ||
        ((fields & UI_STYLE_CHILD_HORIZONTAL) && !member(codec, &child_horizontal, UI_ALIGN_COUNT)) ||
        ((fields & UI_STYLE_CHILD_VERTICAL) && !member(codec, &child_vertical, UI_ALIGN_COUNT)) ||
        ((fields & UI_STYLE_TEXT_VALIGN) && !member(codec, &text_valign, (int)ui_property_enum_count(UI_PROP_TEXT_VALIGN))) ||
        ((fields & UI_STYLE_SHADOW_COLOR) && !color(codec, &value->shadow_color)) ||
        ((fields & UI_STYLE_SHADOW_OFFSET) && !vector(codec, &value->shadow_offset))) return false;
    value->horizontal = (UiAlign)horizontal;
    value->vertical = (UiAlign)vertical;
    value->child_horizontal = (UiAlign)child_horizontal;
    value->child_vertical = (UiAlign)child_vertical;
    value->text_valign = (UiAlign)text_valign;
    return ui_valid_style(*value) || invalid(codec, "UI theme style is outside the supported range");
}

static bool typography_fields(ThemeCodec *codec, UiThemeStyle *style)
{
    uint8_t fields = (uint8_t)style->text_fields;
    if (!byte(codec, &fields) || (fields & ~UI_TEXT_FIELDS)) return invalid(codec, "invalid UI theme typography fields");
    style->text_fields = fields;
    TextLayoutOptions *value = &style->text;
    int alignment = value->align, direction = value->direction;
    if (((fields & UI_TEXT_ALIGN) && !member(codec, &alignment, TEXT_ALIGN_COUNT)) ||
        ((fields & UI_TEXT_WRAP) && !real(codec, &value->wrap)) ||
        ((fields & UI_TEXT_SPACING) && !real(codec, &value->spacing)) ||
        ((fields & UI_TEXT_LINE_SPACING) && !real(codec, &value->line_spacing)) ||
        ((fields & UI_TEXT_DIRECTION) && !member(codec, &direction, TEXT_DIRECTION_COUNT))) return false;
    value->align = (TextAlign)alignment;
    value->direction = (TextDirection)direction;
    return (ui_property_number_valid(UI_PROP_TEXT_WRAP, value->wrap) &&
            ui_property_number_valid(UI_PROP_LETTER_SPACING, value->spacing) &&
            ui_property_number_valid(UI_PROP_LINE_SPACING, value->line_spacing)) ||
           invalid(codec, "UI theme typography is outside the supported range");
}

static bool color(ThemeCodec *codec, uint32_t *value)
{
    uint64_t bits = *value;
    if (!word(codec, 4, &bits)) return false;
    *value = (uint32_t)bits;
    return true;
}

static bool palette(ThemeCodec *codec, UiTheme *value)
{
    uint8_t defined = (uint8_t)value->defined;
    if (!byte(codec, &defined)) return false;
    value->defined = defined;
    for (unsigned i = 0; i < UI_COLOR_COUNT; ++i) {
        if ((defined & (1u << i)) && !color(codec, &value->colors[i])) return false;
    }
    return true;
}

static bool patch_rect(ThemeCodec *codec, uint16_t rectangle[4])
{
    for (unsigned i = 0; i < 4; ++i) {
        uint64_t value = rectangle[i];
        if (!word(codec, 2, &value)) return false;
        rectangle[i] = (uint16_t)value;
    }
    return true;
}

static bool ninepatch(ThemeCodec *codec, NinepatchValue *value)
{
    if (!patch_rect(codec, value->source) || !patch_rect(codec, value->borders) ||
        !byte(codec, &value->mode) || !byte(codec, &value->edges) || !byte(codec, &value->center)) return false;
    Value canonical;
    const char *error = value_ninepatch(ninepatch_geometry(*value), &canonical);
    return !error || invalid(codec, error);
}

static bool rectangle(ThemeCodec *codec, Rect *region)
{
    if (!codec->input && !ui_theme_image_region(*region)) return invalid(codec, "invalid UI theme image region");
    uint32_t box[4] = {(uint32_t)region->x, (uint32_t)region->y, (uint32_t)region->width, (uint32_t)region->height};
    for (size_t i = 0; i < 4; ++i) {
        if (!count(codec, &box[i])) return false;
    }
    *region = (Rect){box[0], box[1], box[2], box[3]};
    return ui_theme_image_region(*region) || invalid(codec, "invalid UI theme image region");
}

static bool paint(ThemeCodec *codec, UiKind control, UiThemePaintRecord *record)
{
    if (!byte(codec, &record->part) || !byte(codec, &record->state) ||
        !ui_control_part_accepts(control, (UiPart)record->part, (UiPartState)record->state))
        return invalid(codec, "UI theme part or interaction state does not apply to its control");
    uint8_t flags = (record->image.length ? 1 : 0) | (record->has_region ? 2 : 0) | (record->has_patch ? 4 : 0);
    if (!byte(codec, &flags) || flags > 7 || (flags && !(flags & 1)))
        return invalid(codec, "invalid UI theme image or patch flags");
    record->has_region = (flags & 2) != 0;
    record->has_patch = (flags & 4) != 0;
    if (!color(codec, &record->color)) return false;
    if ((flags & 1) && (!text(codec, &record->image, ARCHIVE_NAME_LIMIT, true) || !record->image.length))
        return invalid(codec, "UI theme image path must be nonempty");
    return (!record->has_region || rectangle(codec, &record->region)) &&
           (!record->has_patch || ninepatch(codec, &record->patch));
}

static bool rule(ThemeCodec *codec, UiThemeRuleRecord *record, Arena *arena)
{
    if (!byte(codec, &record->control) || record->control >= UI_CONTROL_COUNT)
        return invalid(codec, "invalid UI theme control selector");
    if (!text(codec, &record->variation, UI_THEME_VARIATION_LIMIT, false)) return false;
    if (codec->input) record->style.style = ui_default_style(UI_ALL);
    if (!style_fields(codec, &record->style)) return false;
    if (record->control != UI_ALL &&
        (((record->style.fields & UI_STYLE_CHILD_HORIZONTAL) && !ui_property_applies((UiKind)record->control, UI_PROP_CHILD_HORIZONTAL)) ||
         ((record->style.fields & UI_STYLE_CHILD_VERTICAL) && !ui_property_applies((UiKind)record->control, UI_PROP_CHILD_VERTICAL))))
        return invalid(codec, "UI theme child alignment does not apply to its control");
    if (record->control != UI_ALL && record->control != UI_LABEL &&
        (record->style.fields & (UI_STYLE_SHADOW_COLOR | UI_STYLE_SHADOW_OFFSET)))
        return invalid(codec, "UI theme text shadow does not apply to its control");
    if (!typography_fields(codec, &record->style) ||
        !text(codec, &record->font, ARCHIVE_NAME_LIMIT, true) || !palette(codec, &record->colors) ||
        !count(codec, &record->paint_count)) return false;
    if (record->paint_count > UI_PART_COUNT * UI_PART_STATE_COUNT ||
        record->paint_count > UI_THEME_PAINT_LIMIT - codec->paint_count)
        return invalid(codec, "UI theme paint count is out of bounds");
    codec->paint_count += record->paint_count;
    if (codec->input && record->paint_count) {
        if (record->paint_count > (codec->input->count - codec->offset) / 7)
            return invalid(codec, "truncated UI theme paints");
        record->paints = arena_alloc(arena, record->paint_count * sizeof *record->paints);
        if (!record->paints) return invalid(codec, "out of memory reading UI theme paints");
        memset(record->paints, 0, record->paint_count * sizeof *record->paints);
    }
    for (uint32_t i = 0; i < record->paint_count; ++i) {
        if (!paint(codec, (UiKind)record->control, &record->paints[i])) return false;
        if (i && ui_theme_paint_order(&record->paints[i - 1], &record->paints[i]) >= 0)
            return invalid(codec, "UI theme repeats a paint or has noncanonical paint order");
    }
    return true;
}

static bool body(ThemeCodec *codec, UiThemeDefinition *theme)
{
    if (!count(codec, &theme->count)) return false;
    if (theme->count > UI_THEME_RULE_LIMIT) return invalid(codec, "UI theme rule count is out of bounds");
    if (codec->input && theme->count) {
        if (theme->count > (codec->input->count - codec->offset) / 7)
            return invalid(codec, "truncated UI theme rules");
        theme->rules = arena_alloc(&theme->arena, theme->count * sizeof *theme->rules);
        if (!theme->rules) return invalid(codec, "out of memory reading UI theme rules");
        memset(theme->rules, 0, theme->count * sizeof *theme->rules);
    }
    for (uint32_t i = 0; i < theme->count; ++i) {
        if (!rule(codec, &theme->rules[i], &theme->arena)) return false;
        if (i && ui_theme_rule_order(&theme->rules[i - 1], &theme->rules[i]) >= 0)
            return invalid(codec, "UI theme repeats a rule or has noncanonical rule order");
    }
    return true;
}

const char *ui_theme_encode(UiThemeDefinition *theme, FileBytes *bytes)
{
    ThemeCodec codec = {.version = THEME_VERSION};
    for (uint32_t i = 0; i < theme->count; ++i) {
        if (theme->rules[i].style.fields & ~(unsigned)UINT8_MAX) {
            codec.version = THEME_EXTENDED_STYLE_VERSION;
            break;
        }
    }
    uint8_t header[THEME_HEADER] = {0};
    memcpy(header, magic, sizeof magic);
    binary_store_word(header + 8, 2, true, codec.version);
    if (!append(&codec, header, sizeof header) || !body(&codec, theme)) {
        free(codec.output.data);
        return codec.error;
    }
    size_t size = codec.output.count - THEME_HEADER;
    binary_store_word(codec.output.data + 12, 4, true, size);
    binary_store_word(codec.output.data + 16, 4, true, crc32(0, codec.output.data + THEME_HEADER, (uInt)size));
    *bytes = codec.output;
    return NULL;
}

const char *ui_theme_decode(const FileBytes *bytes, UiThemeDefinition *theme)
{
    if (bytes->count < THEME_HEADER || bytes->count > UI_THEME_FILE_LIMIT || memcmp(bytes->data, magic, sizeof magic))
        return "invalid UI theme header or file size";
    unsigned version = (unsigned)binary_load_word(bytes->data + 8, 2, true);
    if (version != THEME_VERSION && version != THEME_EXTENDED_STYLE_VERSION) return "unsupported UI theme version";
    size_t size = bytes->count - THEME_HEADER;
    if (binary_load_word(bytes->data + 10, 2, true) || binary_load_word(bytes->data + 12, 4, true) != size)
        return "invalid UI theme flags or body length";
    if (binary_load_word(bytes->data + 16, 4, true) != crc32(0, bytes->data + THEME_HEADER, (uInt)size))
        return "UI theme checksum failed";
    ThemeCodec codec = {.input = bytes, .offset = THEME_HEADER, .version = version};
    if (!body(&codec, theme)) return codec.error;
    return codec.offset == bytes->count ? NULL : "unexpected trailing UI theme data";
}

const char *ui_theme_read_project(const char *root, Text path, FileBytes *bytes, UiThemeDefinition *theme)
{
    if (!ui_theme_path(path)) return "expected a project-relative .uitheme asset";
    char *file = file_project_asset_path(root, path);
    if (!file) return "cannot resolve UI theme as a project-relative regular file";
    int status = ui_asset_read_local(file, UI_THEME_FILE_LIMIT, bytes);
    free(file);
    return status ? strerror(status) : ui_theme_decode(bytes, theme);
}

typedef struct {
    Heap heap;
    Value seen;
    const char *(*visit)(void *context, Text path);
    void *context;
} ThemeAssetVisitor;

static const char *visit_path(ThemeAssetVisitor *visitor, Text path)
{
    if (!path.length) return NULL;
    HeapStatus status = HEAP_OK;
    if (visitor->seen.kind != VALUE_DICT)
        status = heap_make_dict(&visitor->heap, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &visitor->seen);
    bool seen = false;
    Value key = value_string(path);
    if (!status) status = heap_dict_contains(&visitor->heap, visitor->seen, key, &seen);
    if (!status && !seen) status = heap_dict_set(&visitor->heap, visitor->seen, key, value_bool(true), TYPE_BOOL);
    if (status) return heap_status_message(status);
    return seen ? NULL : visitor->visit(visitor->context, path);
}

const char *ui_theme_visit_assets(const UiThemeDefinition *definition,
                                  const char *(*visit)(void *context, Text path), void *context)
{
    ThemeAssetVisitor visitor = {.visit = visit, .context = context};
    const char *failure = NULL;
    for (uint32_t i = 0; !failure && i < definition->count; ++i) {
        const UiThemeRuleRecord *rule = &definition->rules[i];
        failure = visit_path(&visitor, rule->font);
        for (uint32_t j = 0; !failure && j < rule->paint_count; ++j)
            failure = visit_path(&visitor, rule->paints[j].image);
    }
    heap_destroy(&visitor.heap);
    return failure;
}

typedef struct {
    const char *root;
    StringBuilder *detail;
    Heap *heap;
    Value missing;
} ThemeCheck;

static const char *check_resource(void *context, Text path)
{
    ThemeCheck *check = context;
    errno = 0;
    char *file = file_project_asset_path(check->root, path);
    if (file) {
        free(file);
        return NULL;
    }
    if (check->heap && (errno == ENOENT || errno == ENOTDIR)) {
        Value key = value_string(path);
        bool known = false;
        HeapStatus status = heap_dict_contains(check->heap, check->missing, key, &known);
        if (!status && known) status = heap_dict_set(check->heap, check->missing, key, value_bool(true), TYPE_BOOL);
        if (status) return heap_status_message(status);
        if (known) return NULL;
    }
    string_builder_append(check->detail, path);
    return "cannot resolve UI theme resource";
}

const char *ui_theme_check_resources(const char *root, const UiThemeDefinition *definition, StringBuilder *detail)
{
    ThemeCheck check = {.root = root, .detail = detail};
    return ui_theme_visit_assets(definition, check_resource, &check);
}

static const char *record_repair_path(void *context, Text path)
{
    ThemeCheck *check = context;
    HeapStatus status = heap_dict_set(check->heap, check->missing, value_string(path), value_bool(false), TYPE_BOOL);
    return status ? heap_status_message(status) : NULL;
}

const char *ui_theme_check_repair_resources(const char *root, const UiThemeDefinition *definition,
                                            const UiThemeDefinition *previous, Heap *heap, Value *missing,
                                            StringBuilder *detail)
{
    ThemeCheck check = {.root = root, .detail = detail, .heap = heap};
    HeapStatus status = heap_make_dict(heap, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &check.missing);
    if (status) return heap_status_message(status);
    const char *failure = ui_theme_visit_assets(previous, record_repair_path, &check);
    if (!failure) failure = ui_theme_visit_assets(definition, check_resource, &check);
    if (!failure) *missing = check.missing;
    return failure;
}
