#include "ui_internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    UiStyle style;
    unsigned fields;
    Font *font;
    TextLayoutOptions typography;
    unsigned text_fields;
    UiTheme colors;
    UiSkin skin;
    UiPartRule *parts;
} UiThemeRule;

typedef struct UiThemeVariation {
    struct UiThemeVariation *next;
    Text name;
    UiKind kind;
    UiThemeRule rule;
} UiThemeVariation;

typedef struct {
    UiKind kind;
    Text variation;
    unsigned style_fields;
} ThemeSelector;

struct UiThemeResource {
    size_t references;
    UiNode *attached;
    UiThemeVariation *variations;
    UiThemeRule rules[UI_CONTROL_COUNT];
};

static UiThemeRule *find_variation(const UiThemeResource *theme, UiKind kind, Text name)
{
    for (UiThemeVariation *item = theme->variations; item; item = item->next) {
        if (item->kind == kind && text_equal(item->name, name)) return &item->rule;
    }
    return NULL;
}

static UiThemeRule *theme_rule(UiThemeResource *theme, UiKind kind, Text name)
{
    if (!name.length) return &theme->rules[kind];
    UiThemeRule *rule = find_variation(theme, kind, name);
    if (rule) return rule;
    UiThemeVariation *item = calloc(1, sizeof *item + name.length);
    if (!item) return NULL;
    char *buffer = (char *)(item + 1);
    memcpy(buffer, name.data, name.length);
    item->name = (Text){buffer, name.length};
    item->kind = kind;
    item->next = theme->variations;
    theme->variations = item;
    return &item->rule;
}

static bool variation_changes_layout(const UiNode *node, Text name)
{
    if (!name.length) return false;
    for (const UiNode *ancestor = node; ancestor; ancestor = ancestor->parent) {
        const UiThemeResource *theme = ancestor->theme_resource;
        if (theme) {
            const UiThemeRule *specific = find_variation(theme, node->kind, name);
            const UiThemeRule *all = find_variation(theme, UI_ALL, name);
            if ((specific && (specific->fields || specific->font || specific->text_fields)) ||
                (all && (all->fields || all->font || all->text_fields))) return true;
        }
    }
    return false;
}

static void copy_style(UiStyle *target, const UiStyle *source, unsigned fields)
{
    if (fields & UI_STYLE_SIZE) { target->size = source->size; }
    if (fields & UI_STYLE_MINIMUM) { target->minimum = source->minimum; }
    if (fields & UI_STYLE_PADDING) { target->padding = source->padding; }
    if (fields & UI_STYLE_MARGIN) { target->margin = source->margin; }
    if (fields & UI_STYLE_SPACING) { target->spacing = source->spacing; }
    if (fields & UI_STYLE_HORIZONTAL) { target->horizontal = source->horizontal; }
    if (fields & UI_STYLE_VERTICAL) { target->vertical = source->vertical; }
    if (fields & UI_STYLE_FONT_SIZE) { target->font_size = source->font_size; }
    if (fields & UI_STYLE_CHILD_HORIZONTAL) { target->child_horizontal = source->child_horizontal; }
    if (fields & UI_STYLE_CHILD_VERTICAL) { target->child_vertical = source->child_vertical; }
    if (fields & UI_STYLE_TEXT_VALIGN) { target->text_valign = source->text_valign; }
    if (fields & UI_STYLE_SHADOW_COLOR) { target->shadow_color = source->shadow_color; }
    if (fields & UI_STYLE_SHADOW_OFFSET) { target->shadow_offset = source->shadow_offset; }
}

void ui_merge_colors(UiTheme *target, const UiTheme *source, unsigned fields)
{
    fields &= source->defined;
    if (!fields) {
        return;
    }
    for (unsigned i = 0; i < UI_COLOR_COUNT; ++i) {
        if (fields & (1u << i)) {
            target->colors[i] = source->colors[i];
        }
    }
    target->defined |= fields;
}

void ui_destroy_skin(UiSkin *skin)
{
    for (size_t i = 0; i < UI_SKIN_COUNT; ++i) {
        image_destroy(skin->images[i]);
    }
}

const char *ui_replace_skin(UiSkin *skin, const UiSkinSpec *spec)
{
    UiInsets b = spec->borders;
    if (!ui_valid_insets(b)) {
        return "invalid UI skin borders";
    }
    UiSkin replacement = {.borders = b};
    if (spec->patch) {
        Value checked;
        const char *failure = value_ninepatch(ninepatch_geometry(*spec->patch), &checked);
        if (failure) {
            return failure;
        }
        replacement.patch = checked.as.ninepatch;
        replacement.has_patch = true;
    }
    for (size_t i = 0; i < UI_SKIN_COUNT; ++i) {
        if (!spec->images[i]) {
            continue;
        }
        ImageView view = image_view(spec->images[i]);
        if (replacement.has_patch) {
            const uint16_t *region = replacement.patch.source;
            if (region[0] + region[2] > view.width || region[1] + region[3] > view.height) {
                ui_destroy_skin(&replacement);
                return "UI skin ninepatch lies outside the image";
            }
        } else if (b.left + b.right > view.width || b.top + b.bottom > view.height) {
            ui_destroy_skin(&replacement);
            return "UI skin borders exceed the image dimensions";
        }
        const char *failure = image_clone(spec->images[i], &replacement.images[i]);
        if (failure) {
            ui_destroy_skin(&replacement);
            return failure;
        }
        replacement.defined = true;
    }
    ui_destroy_skin(skin);
    *skin = replacement;
    return NULL;
}

static void destroy_part(UiPartRule *rule)
{
    image_destroy(rule->image);
    free(rule);
}

static void destroy_parts(UiPartRule *rule)
{
    while (rule) {
        UiPartRule *next = rule->next;
        destroy_part(rule);
        rule = next;
    }
}

void ui_destroy_node_overrides(UiNodeOverrides *style)
{
    if (style) {
        destroy_parts(style->rules);
        if (style->drag) {
            UiDragCallbacks callbacks = style->drag->callbacks;
            value_release(callbacks.get_data);
            value_release(callbacks.can_drop);
            value_release(callbacks.on_drop);
            value_release(callbacks.preview);
            free(style->drag);
        }
        free((char *)style->variation.data);
        free((char *)style->toggle_group.data);
        free(style);
    }
}

static const char *set_part(UiPartRule **head, UiPart part, UiPartState state, Text variation,
                            const UiPartPaint *paint)
{
    if (variation.length > 128) {
        return "UI theme variation names are limited to 128 bytes";
    }
    UiPartRule **slot = head;
    while (*slot && ((*slot)->part != part || (*slot)->state != state || !text_equal((*slot)->variation, variation))) {
        slot = &(*slot)->next;
    }
    UiPartRule *old = *slot;
    if (!paint) {
        if (old) {
            *slot = old->next;
            destroy_part(old);
        }
        return NULL;
    }
    if (paint->patch) {
        if (!paint->image) {
            return "a UI component ninepatch requires an image";
        }
        ImageView image = image_view(paint->image);
        const uint16_t *region = paint->patch->source;
        if (region[0] + region[2] > image.width || region[1] + region[3] > image.height) {
            return "UI component ninepatch lies outside the image";
        }
    }
    UiPartRule *rule = calloc(1, sizeof *rule + variation.length);
    if (!rule) {
        return "out of memory creating UI skin component";
    }
    if (paint->image) {
        const char *failure = image_clone(paint->image, &rule->image);
        if (failure) {
            free(rule);
            return failure;
        }
    }
    if (paint->patch) rule->patch = *paint->patch;
    if (variation.length) {
        char *name = (char *)(rule + 1);
        memcpy(name, variation.data, variation.length);
        rule->variation = (Text){name, variation.length};
    }
    rule->part = part;
    rule->state = state;
    rule->color = paint->color;
    rule->next = old ? old->next : NULL;
    *slot = rule;
    if (old) {
        destroy_part(old);
    }
    return NULL;
}

static const UiPartRule *find_part(const UiPartRule *rules, UiPart part, UiPartState state, UiPartState fallback, Text variation)
{
    const UiPartRule *best = NULL;
    int priority = 0;
    for (; rules; rules = rules->next) {
        if (rules->part != part || (rules->variation.length && !text_equal(rules->variation, variation))) {
            continue;
        }
        int match = rules->state == state ? 3 : rules->state == fallback ? 2 : rules->state == UI_PART_NORMAL ? 1 : 0;
        if (match && rules->variation.length) match += 3;
        if (match > priority) {
            best = rules;
            priority = match;
        }
    }
    return best;
}

const UiPartRule *ui_part_rule(const UiNode *node, UiPart part, UiPartState state, UiPartState fallback)
{
    const UiNodeOverrides *style = node->node_overrides;
    const UiPartRule *rule = style ? find_part(style->rules, part, state, fallback, (Text){0}) : NULL;
    if (rule || !node->has_themed_parts) {
        return rule;
    }
    Text variation = style ? style->variation : (Text){0};
    for (const UiNode *ancestor = node; ancestor; ancestor = ancestor->parent) {
        const UiThemeResource *theme = ancestor->theme_resource;
        if (theme) {
            rule = find_part(theme->rules[node->kind].parts, part, state, fallback, variation);
            if (rule && (!variation.length || rule->variation.length)) return rule;
            const UiPartRule *general = find_part(theme->rules[UI_ALL].parts, part, state, fallback, variation);
            if (general && (!rule || general->variation.length)) return general;
            if (rule) return rule;
        }
    }
    return NULL;
}

double ui_part_line_thickness(const UiPartRule *rule, bool horizontal)
{
    if (!rule || !rule->image) return 1;
    if (rule->patch.source[2]) return rule->patch.source[horizontal ? 3 : 2];
    ImageView view = image_view(rule->image);
    return horizontal ? view.height : view.width;
}

const char *ui_set_part(UiNode *node, UiPart part, UiPartState state, const UiPartPaint *paint)
{
    if (!ui_control_part_accepts(node->kind, part, state))
        return "UI skin part or interaction state does not apply to this control";
    UiNodeOverrides *style = node->node_overrides;
    UiPartRule *empty = NULL;
    const char *failure = set_part(style ? &style->rules : &empty, part, state, (Text){0}, paint);
    if (!failure && empty) {
        style = calloc(1, sizeof *style);
        if (!style) {
            destroy_parts(empty);
            return "out of memory creating UI skin overrides";
        }
        style->rules = empty;
        node->node_overrides = style;
    }
    return failure;
}

const char *ui_set_variation(UiNode *node, Text variation)
{
    if (variation.length > 128) return "UI theme variation names are limited to 128 bytes";
    UiNodeOverrides *style = node->node_overrides;
    if (style && text_equal(style->variation, variation)) return NULL;
    char *name = variation.length ? malloc(variation.length) : NULL;
    if (variation.length && !name) return "out of memory copying UI theme variation";
    if (name) {
        memcpy(name, variation.data, variation.length);
        if (!style) {
            style = calloc(1, sizeof *style);
            if (!style) {
                free(name);
                return "out of memory creating UI skin overrides";
            }
            node->node_overrides = style;
        }
    }
    if (style) {
        bool layout = variation_changes_layout(node, style->variation) || variation_changes_layout(node, variation);
        free((char *)style->variation.data);
        style->variation = (Text){name, variation.length};
        ui_refresh_appearance(node);
        if (layout) {
            if (ui_has_header(node->kind)) ui_pages(node)->headers_dirty = true;
            ui_dirty(node, true);
        }
    }
    return NULL;
}

TextAlign ui_text_alignment(const UiNode *node)
{
    if ((node->text_layout_fields & UI_TEXT_ALIGN) || !(node->themed_text_fields & UI_TEXT_ALIGN)) {
        return node->text_style.align;
    }
    return node->themed_alignment;
}

static void copy_typography(TextLayoutOptions *target, const TextLayoutOptions *source, unsigned fields)
{
    if (fields & UI_TEXT_ALIGN) target->align = source->align;
    if (fields & UI_TEXT_WRAP) target->wrap = source->wrap;
    if (fields & UI_TEXT_SPACING) target->spacing = source->spacing;
    if (fields & UI_TEXT_LINE_SPACING) target->line_spacing = source->line_spacing;
    if (fields & UI_TEXT_DIRECTION) target->direction = source->direction;
}

static void appearance_rules(const UiThemeResource *theme, UiKind kind, Text variation, const UiThemeRule *rules[4])
{
    rules[0] = variation.length ? find_variation(theme, kind, variation) : NULL;
    rules[1] = variation.length ? find_variation(theme, UI_ALL, variation) : NULL;
    rules[2] = &theme->rules[kind];
    rules[3] = &theme->rules[UI_ALL];
}

TextLayoutOptions ui_resolved_text_style(const UiNode *node)
{
    TextLayoutOptions options = node->text_style;
    options.align = ui_text_alignment(node);
    unsigned fields = node->text_layout_fields | UI_TEXT_ALIGN;
    if (!(node->themed_text_fields & ~fields)) return options;
    Text variation = node->node_overrides ? node->node_overrides->variation : (Text){0};
    for (const UiNode *ancestor = node; ancestor && (node->themed_text_fields & ~fields); ancestor = ancestor->parent) {
        if (!ancestor->theme_resource) continue;
        const UiThemeRule *rules[4];
        appearance_rules(ancestor->theme_resource, node->kind, variation, rules);
        for (size_t i = 0; i < 4; ++i) {
            if (!rules[i]) continue;
            copy_typography(&options, &rules[i]->typography, rules[i]->text_fields & ~fields);
            fields |= rules[i]->text_fields;
        }
    }
    return options;
}

static bool rule_has_appearance(const UiThemeRule *rule)
{
    return rule->fields || rule->font || rule->text_fields || rule->colors.defined || rule->skin.defined;
}

static void apply_rule(UiNode *node, const UiThemeRule *rule, unsigned *fields)
{
    if (!rule_has_appearance(rule)) return;
    copy_style(&node->style, &rule->style, rule->fields & ~*fields);
    *fields |= rule->fields;
    ui_merge_colors(&node->themed_colors, &rule->colors, ~node->themed_colors.defined);
    if (!node->themed_font) {
        node->themed_font = rule->font;
    }
    if (!node->themed_skin && rule->skin.defined) {
        node->themed_skin = &rule->skin;
    }
    if (!(node->themed_text_fields & UI_TEXT_ALIGN) && (rule->text_fields & UI_TEXT_ALIGN)) {
        node->themed_alignment = rule->typography.align;
    }
    node->themed_text_fields |= (uint8_t)rule->text_fields;
}

static void reset_appearance(UiNode *node)
{
    node->style = node->authored_style;
    node->themed_colors.defined = 0;
    node->themed_font = NULL;
    node->themed_skin = NULL;
    node->has_themed_parts = false;
    node->themed_text_fields = 0;
}

static void apply_theme(UiNode *node, const UiThemeResource *theme, unsigned *fields)
{
    const UiThemeRule *specific = &theme->rules[node->kind];
    const UiThemeRule *general = &theme->rules[UI_ALL];
    node->has_themed_parts |= specific->parts != NULL || general->parts != NULL;
    Text variation = node->node_overrides ? node->node_overrides->variation : (Text){0};
    if (variation.length) {
        const UiThemeRule *named = find_variation(theme, node->kind, variation);
        if (named) apply_rule(node, named, fields);
        named = find_variation(theme, UI_ALL, variation);
        if (named) apply_rule(node, named, fields);
    }
    apply_rule(node, specific, fields);
    apply_rule(node, general, fields);
}

void ui_refresh_appearance(UiNode *node)
{
    reset_appearance(node);
    unsigned fields = node->style_overrides;
    for (const UiNode *ancestor = node; ancestor; ancestor = ancestor->has_theme_ancestor ? ancestor->parent : NULL) {
        if (ancestor->theme_resource) apply_theme(node, ancestor->theme_resource, &fields);
    }
}

static bool theme_matches(const ThemeSelector *selector, const UiNode *node)
{
    return (selector->kind == UI_ALL || selector->kind == node->kind) &&
           (!selector->variation.length || (node->node_overrides &&
            text_equal(selector->variation, node->node_overrides->variation)));
}

static inline void refresh_from_themes(UiNode *node, const UiThemeResource **themes, size_t count)
{
    reset_appearance(node);
    unsigned fields = node->style_overrides;
    for (size_t i = count; i > 0; --i) apply_theme(node, themes[i - 1], &fields);
}

static bool refresh_style_fields(UiNode *node, const UiThemeResource **themes, size_t count, unsigned fields)
{
    // Layout-only rules leave the cached palette, font, typography and skin intact.
    fields &= ~node->style_overrides;
    if (!fields) return false;
    Text variation = node->node_overrides ? node->node_overrides->variation : (Text){0};
    for (size_t i = count; i > 0 && fields; --i) {
        const UiThemeRule *rules[4];
        appearance_rules(themes[i - 1], node->kind, variation, rules);
        for (size_t j = 0; j < 4 && fields; ++j) {
            const UiThemeRule *rule = rules[j];
            if (!rule) continue;
            unsigned applied = fields & rule->fields;
            if (applied) copy_style(&node->style, &rule->style, applied);
            fields &= ~applied;
        }
    }
    if (fields) copy_style(&node->style, &node->authored_style, fields);
    return true;
}

static void refresh_subtree(UiNode *node, bool layout, const UiThemeResource **themes, size_t count)
{
    node->has_theme_ancestor = count != 0;
    if (node->theme_resource) themes[count++] = node->theme_resource;
    refresh_from_themes(node, themes, count);
    node->measure_dirty |= layout;
    node->arrange_dirty |= layout;
    if (layout && ui_has_header(node->kind)) ui_pages(node)->headers_dirty = true;
    for (size_t i = 0; i < node->child_count; ++i) {
        refresh_subtree(node->children[i], layout, themes, count);
    }
    UiNode *tooltip = node->node_overrides ? ui_tooltip(node) : NULL;
    if (tooltip) refresh_subtree(tooltip, layout, themes, count);
}

static bool refresh_matching_subtree(UiNode *node, bool layout, const UiThemeResource **themes, size_t count,
                                     const ThemeSelector *selector)
{
    if (node->theme_resource) themes[count++] = node->theme_resource;
    bool dirty = false;
    if (theme_matches(selector, node)) {
        if (selector->style_fields) {
            dirty = refresh_style_fields(node, themes, count, selector->style_fields) && layout;
        } else {
            refresh_from_themes(node, themes, count);
            dirty = layout;
        }
        if (dirty && ui_has_header(node->kind)) ui_pages(node)->headers_dirty = true;
    }
    for (size_t i = 0; i < node->child_count; ++i) {
        UiNode *child = node->children[i];
        if (refresh_matching_subtree(child, layout, themes, count, selector) && !dirty && ui_in_flow(child))
            dirty = true;
    }
    UiNode *tooltip = node->node_overrides ? ui_tooltip(node) : NULL;
    if (tooltip) refresh_matching_subtree(tooltip, layout, themes, count, selector);
    if (dirty) node->measure_dirty = node->arrange_dirty = true;
    return dirty;
}

static void refresh_with_inheritance(UiNode *node, bool layout, const ThemeSelector *selector)
{
    const UiThemeResource *themes[UI_DEPTH_LIMIT];
    size_t count = 0;
    for (const UiNode *ancestor = node->parent; ancestor; ancestor = ancestor->has_theme_ancestor ? ancestor->parent : NULL) {
        if (ancestor->theme_resource) themes[count++] = ancestor->theme_resource;
    }
    // Descendants extend this path as they are visited. The nearest rule wins.
    for (size_t i = 0; i < count / 2; ++i) {
        const UiThemeResource *first = themes[i];
        themes[i] = themes[count - 1 - i];
        themes[count - 1 - i] = first;
    }
    bool dirty = layout;
    if (selector) dirty = refresh_matching_subtree(node, layout, themes, count, selector);
    else refresh_subtree(node, layout, themes, count);
    if (dirty && ui_in_flow(node)) ui_dirty(node->parent, true);
}

void ui_refresh_theme_tree(UiNode *node)
{
    refresh_with_inheritance(node, true, NULL);
}

static const UiNode *theme_owner(const UiNode *node)
{
    while (node && !node->theme_resource) {
        node = node->has_theme_ancestor ? node->parent : NULL;
    }
    return node;
}

bool ui_same_ancestor_themes(const UiNode *first, const UiNode *second)
{
    while (first != second) {
        first = theme_owner(first);
        second = theme_owner(second);
        if (first == second) break;
        if (!first || !second || first->theme_resource != second->theme_resource) return false;
        first = first->parent;
        second = second->parent;
    }
    return true;
}

static void refresh_attached(UiThemeResource *theme, ThemeSelector selector, bool layout)
{
    bool full = selector.kind == UI_ALL && !selector.variation.length && !selector.style_fields;
    for (UiNode *node = theme->attached; node; node = node->theme_next) {
        bool nested = false;
        for (const UiNode *ancestor = node->parent; ancestor && !nested; ancestor = ancestor->parent) {
            nested = ancestor->theme_resource == theme;
        }
        if (!nested) {
            refresh_with_inheritance(node, layout, full ? NULL : &selector);
        }
    }
}

const char *ui_theme_set_part(UiThemeResource *theme, UiKind kind, UiPart part, UiPartState state, Text variation,
                              const UiPartPaint *paint)
{
    if ((unsigned)kind >= UI_CONTROL_COUNT) return "invalid UI skin control";
    if (!ui_control_part_accepts(kind, part, state))
        return "UI skin part or interaction state does not apply to this control";
    UiPartRule **rules = &theme->rules[kind].parts;
    bool previously_used = *rules != NULL;
    const char *failure = set_part(rules, part, state, variation, paint);
    if (!failure && previously_used != (*rules != NULL)) {
        // Part presence is cached for the entire control, including other variations.
        refresh_attached(theme, (ThemeSelector){.kind = kind}, false);
    }
    return failure;
}

UiThemeResource *ui_theme_create(void)
{
    UiThemeResource *theme = calloc(1, sizeof *theme);
    if (theme) {
        theme->references = 1;
    }
    return theme;
}

void ui_theme_retain(UiThemeResource *theme)
{
    ++theme->references;
}

void ui_theme_release(UiThemeResource *theme)
{
    if (theme && --theme->references == 0) {
        for (size_t i = 0; i < UI_CONTROL_COUNT; ++i) {
            font_destroy(theme->rules[i].font);
            ui_destroy_skin(&theme->rules[i].skin);
            destroy_parts(theme->rules[i].parts);
        }
        while (theme->variations) {
            UiThemeVariation *item = theme->variations;
            theme->variations = item->next;
            font_destroy(item->rule.font);
            free(item);
        }
        free(theme);
    }
}

size_t ui_theme_rule_count(const UiThemeResource *theme)
{
    size_t count = 0;
    for (size_t i = 0; i < UI_CONTROL_COUNT; ++i) {
        const UiThemeRule *rule = &theme->rules[i];
        count += rule_has_appearance(rule) || rule->parts;
    }
    for (const UiThemeVariation *item = theme->variations; item; item = item->next) ++count;
    return count;
}

void ui_unlink_theme(UiNode *node)
{
    if (!node->theme_resource) {
        return;
    }
    if (node->theme_previous) {
        node->theme_previous->theme_next = node->theme_next;
    } else {
        node->theme_resource->attached = node->theme_next;
    }
    if (node->theme_next) {
        node->theme_next->theme_previous = node->theme_previous;
    }
    node->theme_previous = node->theme_next = NULL;
}

void ui_set_theme_resource(UiNode *node, UiThemeResource *theme)
{
    UiThemeResource *old = node->theme_resource;
    if (old == theme) {
        return;
    }
    ui_unlink_theme(node);
    node->theme_resource = theme;
    if (theme) {
        ui_theme_retain(theme);
        node->theme_next = theme->attached;
        if (theme->attached) {
            theme->attached->theme_previous = node;
        }
        theme->attached = node;
    }
    ui_refresh_theme_tree(node);
    ui_theme_release(old);
}

const char *ui_theme_set_style(UiThemeResource *theme, UiKind kind, Text variation, const UiThemeStyle *style)
{
    if (variation.length > 128) return "UI theme variation names are limited to 128 bytes";
    if (!ui_valid_style(style->style)) {
        return "UI theme style received a value outside the supported range";
    }
    Font *font = NULL;
    if (style->set_font && style->font) {
        const char *failure = font_clone(style->font, &font);
        if (failure) {
            return failure;
        }
    }
    UiThemeRule *rule = theme_rule(theme, kind, variation);
    if (!rule) {
        font_destroy(font);
        return "out of memory creating UI theme variation";
    }
    Font *old = rule->font;
    if (style->set_font) {
        rule->font = font;
    }
    copy_typography(&rule->typography, &style->text, style->text_fields);
    rule->text_fields |= style->text_fields;
    copy_style(&rule->style, &style->style, style->fields);
    rule->fields |= style->fields;
    if (style->fields || style->text_fields || style->set_font) {
        unsigned style_fields = !style->set_font && !style->text_fields ? style->fields : 0;
        unsigned paint_fields = UI_STYLE_SHADOW_COLOR | UI_STYLE_SHADOW_OFFSET;
        bool layout = style->set_font || style->text_fields || (style->fields & ~paint_fields);
        refresh_attached(theme, (ThemeSelector){kind, variation, style_fields}, layout);
    }
    if (style->set_font) {
        font_destroy(old);
    }
    return NULL;
}

const char *ui_theme_set_colors(UiThemeResource *theme, UiKind kind, Text variation, const UiTheme *colors)
{
    if (variation.length > 128) return "UI theme variation names are limited to 128 bytes";
    UiThemeRule *rule = theme_rule(theme, kind, variation);
    if (!rule) return "out of memory creating UI theme variation";
    ui_merge_colors(&rule->colors, colors, colors->defined);
    refresh_attached(theme, (ThemeSelector){.kind = kind, .variation = variation}, false);
    return NULL;
}

const char *ui_theme_set_skin(UiThemeResource *theme, UiKind kind, const UiSkinSpec *spec)
{
    const char *failure = ui_replace_skin(&theme->rules[kind].skin, spec);
    if (!failure) {
        refresh_attached(theme, (ThemeSelector){.kind = kind}, true);
    }
    return failure;
}
