#include "ui_internal.h"

#include <stdlib.h>

typedef struct {
    UiStyle style;
    unsigned fields;
    Font *font;
    TextAlign alignment;
    bool has_alignment;
    UiTheme colors;
    UiSkin skin;
} UiThemeRule;

struct UiThemeResource {
    size_t references;
    UiNode *attached;
    UiThemeRule rules[UI_CONTROL_COUNT];
};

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

const UiSkin *ui_effective_skin(const UiNode *node)
{
    return node->skin.defined ? &node->skin : node->has_background ? NULL : node->themed_skin;
}

TextAlign ui_text_alignment(const UiNode *node)
{
    if (node->has_text_alignment || !node->has_themed_alignment) {
        return node->text_style.align;
    }
    return node->themed_alignment;
}

static void apply_rule(UiNode *node, const UiThemeRule *rule, unsigned *fields)
{
    copy_style(&node->style, &rule->style, rule->fields & ~*fields);
    *fields |= rule->fields;
    ui_merge_colors(&node->themed_colors, &rule->colors, ~node->themed_colors.defined);
    if (!node->themed_font) {
        node->themed_font = rule->font;
    }
    if (!node->themed_skin && rule->skin.defined) {
        node->themed_skin = &rule->skin;
    }
    if (!node->has_themed_alignment && rule->has_alignment) {
        node->themed_alignment = rule->alignment;
        node->has_themed_alignment = true;
    }
}

void ui_refresh_appearance(UiNode *node)
{
    node->style = node->authored_style;
    node->themed_colors.defined = 0;
    node->themed_font = NULL;
    node->themed_skin = NULL;
    node->has_themed_alignment = false;
    unsigned fields = node->style_overrides;
    for (const UiNode *ancestor = node; ancestor; ancestor = ancestor->parent) {
        const UiThemeResource *theme = ancestor->theme_resource;
        if (theme) {
            apply_rule(node, &theme->rules[node->kind], &fields);
            apply_rule(node, &theme->rules[UI_ALL], &fields);
        }
    }
}

static void refresh_subtree(UiNode *node, bool layout)
{
    ui_refresh_appearance(node);
    node->measure_dirty |= layout;
    node->arrange_dirty |= layout;
    for (size_t i = 0; i < node->child_count; ++i) {
        refresh_subtree(node->children[i], layout);
    }
}

void ui_refresh_theme_tree(UiNode *node)
{
    if (node->style.visible) {
        ui_dirty(node->parent, true);
    }
    refresh_subtree(node, true);
}

static void refresh_attached(UiThemeResource *theme, bool layout)
{
    for (UiNode *node = theme->attached; node; node = node->theme_next) {
        bool nested = false;
        for (const UiNode *ancestor = node->parent; ancestor && !nested; ancestor = ancestor->parent) {
            nested = ancestor->theme_resource == theme;
        }
        if (!nested) {
            if (layout && node->style.visible) {
                ui_dirty(node->parent, true);
            }
            refresh_subtree(node, layout);
        }
    }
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
        }
        free(theme);
    }
}

size_t ui_theme_rule_count(const UiThemeResource *theme)
{
    size_t count = 0;
    for (size_t i = 0; i < UI_CONTROL_COUNT; ++i) {
        const UiThemeRule *rule = &theme->rules[i];
        count += rule->fields || rule->font || rule->has_alignment || rule->colors.defined || rule->skin.defined;
    }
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

const char *ui_theme_set_style(UiThemeResource *theme, UiKind kind, const UiThemeStyle *style)
{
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
    UiThemeRule *rule = &theme->rules[kind];
    Font *old = rule->font;
    if (style->set_font) {
        rule->font = font;
    }
    if (style->set_alignment) {
        rule->alignment = style->alignment;
        rule->has_alignment = true;
    }
    copy_style(&rule->style, &style->style, style->fields);
    rule->fields |= style->fields;
    refresh_attached(theme, true);
    if (style->set_font) {
        font_destroy(old);
    }
    return NULL;
}

void ui_theme_set_colors(UiThemeResource *theme, UiKind kind, const UiTheme *colors)
{
    ui_merge_colors(&theme->rules[kind].colors, colors, colors->defined);
    refresh_attached(theme, false);
}

const char *ui_theme_set_skin(UiThemeResource *theme, UiKind kind, const UiSkinSpec *spec)
{
    const char *failure = ui_replace_skin(&theme->rules[kind].skin, spec);
    if (!failure) {
        refresh_attached(theme, true);
    }
    return failure;
}
