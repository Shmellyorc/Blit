#include "ui_theme_document.h"
#include "game_value.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    UiPropertyId property;
    unsigned flag;
    size_t offset;
    bool typography;
} ThemeField;

#define STYLE(id, field) {UI_PROP_##id, UI_STYLE_##id, offsetof(UiStyle, field), false}
#define TEXT_STYLE(id, flag, field) {UI_PROP_##id, UI_TEXT_##flag, offsetof(TextLayoutOptions, field), true}
static const ThemeField theme_fields[] = {
    STYLE(SIZE, size), STYLE(MINIMUM, minimum), STYLE(PADDING, padding), STYLE(MARGIN, margin),
    STYLE(SPACING, spacing), STYLE(HORIZONTAL, horizontal), STYLE(VERTICAL, vertical), STYLE(FONT_SIZE, font_size),
    STYLE(CHILD_HORIZONTAL, child_horizontal), STYLE(CHILD_VERTICAL, child_vertical), STYLE(TEXT_VALIGN, text_valign),
    STYLE(SHADOW_COLOR, shadow_color), STYLE(SHADOW_OFFSET, shadow_offset),
    TEXT_STYLE(TEXT_ALIGN, ALIGN, align), TEXT_STYLE(TEXT_WRAP, WRAP, wrap),
    TEXT_STYLE(LETTER_SPACING, SPACING, spacing), TEXT_STYLE(LINE_SPACING, LINE_SPACING, line_spacing),
    TEXT_STYLE(DIRECTION, DIRECTION, direction),
};
#undef STYLE
#undef TEXT_STYLE

static const ThemeField *theme_field(UiPropertyId property)
{
    for (size_t i = 0; i < sizeof theme_fields / sizeof *theme_fields; ++i) {
        if (theme_fields[i].property == property) return &theme_fields[i];
    }
    return NULL;
}

bool ui_theme_style_property(UiPropertyId property)
{
    return property == UI_PROP_FONT || theme_field(property) != NULL;
}

typedef struct {
    Heap *heap;
    StringBuilder *detail;
    const char *error;
    size_t paint_count;
} ThemeAuthor;

static bool reject(ThemeAuthor *author, const char *error, Text field)
{
    if (field.length) {
        if (author->detail->string) string_builder_append(author->detail, text_from_cstr(" -> "));
        string_builder_append(author->detail, field);
    }
    author->error = error;
    return false;
}

static Value get(Heap *heap, Value object, const char *key)
{
    Value result = {0};
    heap_dict_get(heap, object, value_string(text_from_cstr(key)), &result);
    return result;
}

static Text string(Value value)
{
    return value_type(value) == TYPE_STRING ? value_string_text(value) : (Text){0};
}

static bool known_fields(ThemeAuthor *author, Value object, const char *const *fields, size_t count)
{
    uint32_t token;
    if (object.kind != VALUE_DICT || heap_iterator_open(author->heap, object, &token) != HEAP_OK)
        return reject(author, "expected a UI theme record", (Text){0});
    bool valid = true;
    for (;;) {
        bool present;
        Value key, value;
        HeapStatus status = heap_iterator_next(author->heap, token, &present, &key, &value);
        if (status != HEAP_OK) {
            valid = reject(author, heap_status_message(status), (Text){0});
            break;
        }
        if (!present) break;
        Text name = string(key);
        size_t i = 0;
        while (i < count && !text_equal(name, text_from_cstr(fields[i]))) ++i;
        if (i == count) {
            valid = reject(author, "unknown UI theme field", name);
            break;
        }
    }
    heap_iterator_close(author->heap, token);
    return valid;
}

static bool list_count(ThemeAuthor *author, Value list, size_t limit, uint32_t *count)
{
    size_t size;
    if (list.kind != VALUE_ARRAY || heap_count(author->heap, list, &size) != HEAP_OK || size > limit)
        return reject(author, "expected a UI theme array within its entry limit", (Text){0});
    *count = (uint32_t)size;
    return true;
}

static bool selector(Value value, Type type, unsigned limit, uint8_t *selector)
{
    if (value_type(value) != type || value.as.enumeration.integer < 0 ||
        (uint64_t)value.as.enumeration.integer >= limit) return false;
    *selector = (uint8_t)value.as.enumeration.integer;
    return true;
}

static bool set_typography(UiThemeStyle *style, const ThemeField *field, Value input)
{
    const UiPropertySpec *spec = &ui_property_specs[field->property];
    void *out = (char *)&style->text + field->offset;
    Value converted;
    if (value_coerce(input, spec->type, &converted)) return false;
    switch (spec->type) {
    case TYPE_FLOAT: *(double *)out = converted.as.decimal; break;
    case TYPE_FONT_ALIGN: *(TextAlign *)out = (TextAlign)converted.as.enumeration.integer; break;
    case TYPE_FONT_DIRECTION: *(TextDirection *)out = (TextDirection)converted.as.enumeration.integer; break;
    default: return false;
    }
    style->text_fields |= field->flag;
    return true;
}

static bool read_style(ThemeAuthor *author, UiThemeRuleRecord *rule, Value values)
{
    if (values.kind == VALUE_NIL) return true;
    Heap *heap = author->heap;
    uint32_t iterator;
    if (values.kind != VALUE_DICT || heap_iterator_open(heap, values, &iterator) != HEAP_OK)
        return reject(author, "expected a UI theme style record", text_from_cstr("style"));
    const char *error = NULL;
    Text name = {0};
    for (;;) {
        bool present;
        Value key, input;
        HeapStatus status = heap_iterator_next(heap, iterator, &present, &key, &input);
        if (status != HEAP_OK) error = heap_status_message(status);
        if (error || !present) break;
        name = string(key);
        UiPropertyId id = ui_property_lookup(name);
        if (id == UI_PROP_FONT) {
            rule->font = string(input);
            if (!archive_path_valid(rule->font)) error = "expected a project-relative theme font";
        } else {
            const ThemeField *field = theme_field(id);
            if (!field) error = "unknown UI theme style property";
            else if (field->typography) {
                if (!set_typography(&rule->style, field, input)) error = "invalid UI theme typography value";
            } else {
                UiLayoutOptions layout = {0};
                UiKind kind = rule->control == UI_ALL ?
                    (id == UI_PROP_SHADOW_COLOR || id == UI_PROP_SHADOW_OFFSET ? UI_LABEL : UI_STACKPANEL) : (UiKind)rule->control;
                error = ui_style_property(kind, id, input, &rule->style.style, &layout, &rule->style.fields);
            }
        }
        if (error) break;
    }
    heap_iterator_close(heap, iterator);
    return !error || reject(author, error, name);
}

static bool read_colors(ThemeAuthor *author, UiTheme *colors, Value values)
{
    if (values.kind == VALUE_NIL) return true;
    Heap *heap = author->heap;
    uint32_t iterator;
    if (values.kind != VALUE_DICT || heap_iterator_open(heap, values, &iterator) != HEAP_OK)
        return reject(author, "expected a UI theme palette record", text_from_cstr("colors"));
    const char *error = NULL;
    Text name = {0};
    for (;;) {
        bool present;
        Value key, value;
        HeapStatus status = heap_iterator_next(heap, iterator, &present, &key, &value);
        if (status != HEAP_OK) error = heap_status_message(status);
        if (error || !present) break;
        name = string(key);
        unsigned i = 0;
        while (i < UI_COLOR_COUNT && !text_equal(name, ui_theme_color_names[i])) ++i;
        if (i == UI_COLOR_COUNT || value.kind != VALUE_COLOR) {
            error = "expected a recognized UI theme color name and color value";
            break;
        }
        colors->colors[i] = value.as.color;
        colors->defined |= 1u << i;
    }
    heap_iterator_close(heap, iterator);
    return !error || reject(author, error, name);
}

static bool read_paint(ThemeAuthor *author, Value value, UiThemePaintRecord *paint)
{
    static const char *const fields[] = {"part", "state", "color", "image", "region", "patch"};
    if (!known_fields(author, value, fields, sizeof fields / sizeof *fields)) return false;
    Heap *heap = author->heap;
    Value part = get(heap, value, "part"), state = get(heap, value, "state");
    Value color = get(heap, value, "color"), image = get(heap, value, "image");
    Value region = get(heap, value, "region"), patch = get(heap, value, "patch");
    if (!selector(part, TYPE_UI_PART, UI_PART_COUNT, &paint->part) ||
        (state.kind != VALUE_NIL && !selector(state, TYPE_UI_PART_STATE, UI_PART_STATE_COUNT, &paint->state)))
        return reject(author, "expected a UI part and optional interaction state", text_from_cstr("parts"));
    if ((color.kind != VALUE_NIL && color.kind != VALUE_COLOR) ||
        (color.kind == VALUE_NIL && image.kind == VALUE_NIL))
        return reject(author, "UI theme paint requires a color or image", text_from_cstr("color"));
    paint->color = color.kind == VALUE_COLOR ? color.as.color : UINT32_MAX;
    if (image.kind != VALUE_NIL) {
        paint->image = string(image);
        if (!archive_path_valid(paint->image))
            return reject(author, "expected a project-relative theme image", text_from_cstr("image"));
    }
    if (region.kind != VALUE_NIL) {
        if (!paint->image.length || region.kind != VALUE_RECT || !ui_theme_image_region(region.as.rect))
            return reject(author, "expected an image and a positive whole-pixel region", text_from_cstr("region"));
        paint->region = region.as.rect;
        paint->has_region = true;
    }
    if (patch.kind != VALUE_NIL) {
        if (!paint->image.length || patch.kind != VALUE_NINEPATCH)
            return reject(author, "expected an image and a native ninepatch value", text_from_cstr("patch"));
        paint->patch = patch.as.ninepatch;
        paint->has_patch = true;
    }
    return true;
}

static bool read_rule(ThemeAuthor *author, UiThemeDefinition *theme, Value input, UiThemeRuleRecord *rule)
{
    static const char *const fields[] = {"control", "variation", "style", "colors", "parts"};
    if (!known_fields(author, input, fields, sizeof fields / sizeof *fields)) return false;
    Heap *heap = author->heap;
    if (!selector(get(heap, input, "control"), TYPE_UI_CONTROL, UI_CONTROL_COUNT, &rule->control))
        return reject(author, "expected a UI theme control selector", text_from_cstr("control"));
    Value variation = get(heap, input, "variation");
    if (variation.kind != VALUE_NIL && value_type(variation) != TYPE_STRING)
        return reject(author, "expected a UI theme variation name", text_from_cstr("variation"));
    rule->variation = string(variation);
    rule->style.style = ui_default_style(UI_ALL);
    if (!read_style(author, rule, get(heap, input, "style")) ||
        !read_colors(author, &rule->colors, get(heap, input, "colors"))) return false;
    Value paints = get(heap, input, "parts");
    if (paints.kind == VALUE_NIL) return true;
    if (!list_count(author, paints, UI_PART_COUNT * UI_PART_STATE_COUNT, &rule->paint_count)) return false;
    if (rule->paint_count > UI_THEME_PAINT_LIMIT - author->paint_count)
        return reject(author, "UI theme paint count exceeds its limit", text_from_cstr("parts"));
    author->paint_count += rule->paint_count;
    if (rule->paint_count) {
        rule->paints = arena_alloc(&theme->arena, rule->paint_count * sizeof *rule->paints);
        if (!rule->paints) return reject(author, "out of memory creating UI theme paints", (Text){0});
        memset(rule->paints, 0, rule->paint_count * sizeof *rule->paints);
    }
    for (uint32_t i = 0; i < rule->paint_count; ++i) {
        Value entry;
        HeapStatus status = heap_array_get(heap, paints, i, &entry);
        if (status != HEAP_OK) return reject(author, heap_status_message(status), (Text){0});
        if (!read_paint(author, entry, &rule->paints[i])) return false;
    }
    if (rule->paint_count > 1) qsort(rule->paints, rule->paint_count, sizeof *rule->paints, ui_theme_paint_order);
    return true;
}

const char *ui_theme_compile_document(Heap *heap, Value document, UiThemeDefinition *theme, StringBuilder *detail)
{
    static const char *const fields[] = {"rules"};
    ThemeAuthor author = {.heap = heap, .detail = detail};
    if (!known_fields(&author, document, fields, sizeof fields / sizeof *fields)) return author.error;
    Value rules = get(heap, document, "rules");
    if (!list_count(&author, rules, UI_THEME_RULE_LIMIT, &theme->count)) return author.error;
    if (theme->count) {
        theme->rules = arena_alloc(&theme->arena, theme->count * sizeof *theme->rules);
        if (!theme->rules) return "out of memory creating UI theme rules";
        memset(theme->rules, 0, theme->count * sizeof *theme->rules);
    }
    for (uint32_t i = 0; i < theme->count; ++i) {
        Value entry;
        HeapStatus status = heap_array_get(heap, rules, i, &entry);
        if (status != HEAP_OK) return heap_status_message(status);
        if (!read_rule(&author, theme, entry, &theme->rules[i])) return author.error;
    }
    if (theme->count > 1) qsort(theme->rules, theme->count, sizeof *theme->rules, ui_theme_rule_order);
    return NULL;
}

typedef struct {
    Heap *heap;
    uint64_t frame;
    AllocationSite site;
    HeapStatus status;
} ThemeReader;

static bool make(ThemeReader *reader, bool list, Value *value)
{
    reader->status = list ? heap_make_array(reader->heap, TYPE_ANY, 0, reader->frame, reader->site, value) :
        heap_make_dict(reader->heap, TYPE_ANY, TYPE_ANY, false, reader->frame, reader->site, value);
    return reader->status == HEAP_OK;
}

static bool put(ThemeReader *reader, Value object, const char *key, Value value)
{
    reader->status = key ? heap_dict_insert(reader->heap, object, value_string(text_from_cstr(key)), value, TYPE_ANY, true) :
                           heap_array_add(reader->heap, object, value, true);
    if (reader->status != HEAP_OK && value_is_managed(value)) heap_free(reader->heap, value);
    value_release(value);
    return reader->status == HEAP_OK;
}

static bool put_text(ThemeReader *reader, Value object, const char *key, Text input)
{
    StringBuilder copy = {0};
    if (!string_builder_append(&copy, input)) {
        string_builder_destroy(&copy);
        reader->status = HEAP_NO_MEMORY;
        return false;
    }
    return put(reader, object, key, string_builder_finish(&copy));
}

static Value enumeration(Type type, int64_t value)
{
    return (Value){.kind = VALUE_ENUM, .as.enumeration = {type, value}};
}

static Value field_value(const UiThemeStyle *style, const ThemeField *field)
{
    const char *base = field->typography ? (const char *)&style->text : (const char *)&style->style;
    const void *member = base + field->offset;
    Type type = ui_property_specs[field->property].type;
    switch (type) {
    case TYPE_FLOAT: return (Value){.kind = VALUE_FLOAT, .as.decimal = *(const double *)member};
    case TYPE_VEC2: return (Value){.kind = VALUE_VEC2, .as.vec2 = *(const Vec2 *)member};
    case TYPE_COLOR: return (Value){.kind = VALUE_COLOR, .as.color = *(const uint32_t *)member};
    case TYPE_RECT: {
        const UiInsets *value = member;
        return (Value){.kind = VALUE_RECT, .as.rect = {value->left, value->top, value->right, value->bottom}};
    }
    case TYPE_UI_ALIGN: return enumeration(type, *(const UiAlign *)member);
    case TYPE_FONT_ALIGN: return enumeration(type, *(const TextAlign *)member);
    case TYPE_FONT_DIRECTION: return enumeration(type, *(const TextDirection *)member);
    default: return (Value){0};
    }
}

static bool write_style(ThemeReader *reader, Value object, const UiThemeRuleRecord *rule)
{
    const UiThemeStyle *style = &rule->style;
    if (!style->fields && !style->text_fields && !rule->font.length) return true;
    Value record;
    if (!make(reader, false, &record)) return false;
    bool ok = true;
    for (size_t i = 0; ok && i < sizeof theme_fields / sizeof *theme_fields; ++i) {
        const ThemeField *field = &theme_fields[i];
        unsigned mask = field->typography ? style->text_fields : style->fields;
        if (mask & field->flag)
            ok = put(reader, record, ui_property_specs[field->property].name.data, field_value(style, field));
    }
    if (ok && rule->font.length) ok = put_text(reader, record, "font", rule->font);
    if (ok) return put(reader, object, "style", record);
    heap_free(reader->heap, record);
    return false;
}

static bool write_colors(ThemeReader *reader, Value object, const UiTheme *colors)
{
    if (!colors->defined) return true;
    Value record;
    if (!make(reader, false, &record)) return false;
    for (unsigned i = 0; i < UI_COLOR_COUNT; ++i) {
        if ((colors->defined & (1u << i)) &&
            !put(reader, record, ui_theme_color_names[i].data, (Value){.kind = VALUE_COLOR, .as.color = colors->colors[i]})) {
            heap_free(reader->heap, record);
            return false;
        }
    }
    return put(reader, object, "colors", record);
}

static bool write_paint(ThemeReader *reader, Value list, const UiThemePaintRecord *paint)
{
    Value record;
    if (!make(reader, false, &record)) return false;
    bool ok = put(reader, record, "part", enumeration(TYPE_UI_PART, paint->part)) &&
              put(reader, record, "state", enumeration(TYPE_UI_PART_STATE, paint->state)) &&
              put(reader, record, "color", (Value){.kind = VALUE_COLOR, .as.color = paint->color}) &&
              (!paint->image.length || put_text(reader, record, "image", paint->image)) &&
              (!paint->has_region || put(reader, record, "region", (Value){.kind = VALUE_RECT, .as.rect = paint->region})) &&
              (!paint->has_patch || put(reader, record, "patch", (Value){.kind = VALUE_NINEPATCH, .as.ninepatch = paint->patch}));
    if (ok) return put(reader, list, NULL, record);
    heap_free(reader->heap, record);
    return false;
}

static bool write_paints(ThemeReader *reader, Value object, const UiThemeRuleRecord *rule)
{
    if (!rule->paint_count) return true;
    Value list;
    if (!make(reader, true, &list)) return false;
    for (uint32_t i = 0; i < rule->paint_count; ++i) {
        if (!write_paint(reader, list, &rule->paints[i])) {
            heap_free(reader->heap, list);
            return false;
        }
    }
    return put(reader, object, "parts", list);
}

static bool write_rule(ThemeReader *reader, Value list, const UiThemeRuleRecord *rule)
{
    Value record;
    if (!make(reader, false, &record)) return false;
    bool ok = put(reader, record, "control", enumeration(TYPE_UI_CONTROL, rule->control)) &&
              (!rule->variation.length || put_text(reader, record, "variation", rule->variation)) &&
              write_style(reader, record, rule) && write_colors(reader, record, &rule->colors) &&
              write_paints(reader, record, rule);
    if (ok) return put(reader, list, NULL, record);
    heap_free(reader->heap, record);
    return false;
}

const char *ui_theme_open_document(Heap *heap, uint64_t frame, AllocationSite site, const UiThemeDefinition *definition,
                                   Value *document)
{
    ThemeReader reader = {.heap = heap, .frame = frame, .site = site};
    Value list, result = {0};
    if (!make(&reader, true, &list)) return heap_status_message(reader.status);
    bool ok = true;
    for (uint32_t i = 0; ok && i < definition->count; ++i) ok = write_rule(&reader, list, &definition->rules[i]);
    if (ok) ok = make(&reader, false, &result);
    if (ok) ok = put(&reader, result, "rules", list);
    else heap_free(heap, list);
    if (ok) *document = result;
    else if (value_is_managed(result)) heap_free(heap, result);
    return ok ? NULL : heap_status_message(reader.status);
}
