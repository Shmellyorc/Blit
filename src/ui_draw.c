#include "ui_internal.h"
#include "ui_input.h"
#include "draw_geometry.h"
#include "game_value.h"
#include "text_draw.h"

#include <math.h>

typedef struct {
    Graphics *graphics;
    ObjectHandle focused;
    ObjectHandle hovered;
    ObjectHandle pressed;
} UiDraw;

static const UiTheme default_theme = {
    .colors = {
        [UI_TEXT_COLOR] = UINT32_C(0xf2f3f8ff),
        [UI_SURFACE_COLOR] = UINT32_C(0x303b57ff),
        [UI_HOVER_COLOR] = UINT32_C(0x425378ff),
        [UI_PRESSED_COLOR] = UINT32_C(0x26314cff),
        [UI_DISABLED_COLOR] = UINT32_C(0x252b3bff),
        [UI_ACCENT_COLOR] = UINT32_C(0x71d2b0ff),
        [UI_FOCUS_COLOR] = UINT32_C(0xb8f4ddff),
    },
};

static bool drawable(Rect rect)
{
    return rect.width > 0 && rect.height > 0;
}

static UiSkinState skin_state(const UiDraw *draw, const UiNode *node, bool enabled)
{
    if (!enabled) {
        return UI_DISABLED;
    }
    if (object_handle_equal(node->handle, draw->pressed)) {
        return UI_PRESSED;
    }
    if (object_handle_equal(node->handle, draw->hovered)) {
        return UI_HOVERED;
    }
    return object_handle_equal(node->handle, draw->focused) ? UI_FOCUSED : UI_NORMAL;
}

static const char *fill(Graphics *graphics, Rect rect, uint32_t color)
{
    return drawable(rect) && (color & 255u) ? draw_rect(graphics, rect, true, 1, color) : NULL;
}

static const char *skin_image(Graphics *graphics, Rect box, Image *image, const UiSkin *skin, uint32_t tint)
{
    if (!drawable(box)) {
        return NULL;
    }
    if (skin->has_patch) {
        PatchDraw options = {.bounds = box, .tint = tint};
        return graphics_draw_ninepatch(graphics, (TextureSource){.image = image},
                                       ninepatch_geometry(skin->patch), &options);
    }
    UiInsets b = skin->borders;
    if (b.left + b.top + b.right + b.bottom > 0) {
        PatchDraw options = {.bounds = box, .tint = tint};
        return graphics_draw_legacy_ninepatch(graphics, (TextureSource){.image = image},
                                              (Rect){b.left, b.top, b.right, b.bottom}, &options);
    }
    ImageView size = image_view(image);
    SpriteDraw options = {.position = {box.x, box.y}, .scale = {box.width / size.width, box.height / size.height},
                          .tint = tint};
    return graphics_blit_image(graphics, image, &options);
}

static const char *draw_background(const UiDraw *draw, const UiNode *node, const UiTheme *theme,
                                   uint32_t tint, UiSkinState state, Image *image, const UiSkin *skin)
{
    uint32_t color = node->background;
    if (image) {
        return skin_image(draw->graphics, node->bounds, image, skin, tint);
    }
    if (!node->has_background) {
        if (theme->defined & (1u << UI_BACKGROUND_COLOR)) {
            color = theme->colors[UI_BACKGROUND_COLOR];
        } else if (node->kind == UI_BUTTON || node->kind == UI_TEXTUREBUTTON ||
                   node->kind == UI_CHECKBOX || node->kind == UI_TEXTBOX ||
                   node->kind == UI_TEXTAREA || node->kind == UI_OPTIONBUTTON) {
            static const UiThemeColor select[UI_SKIN_COUNT] = {
                [UI_NORMAL] = UI_SURFACE_COLOR, [UI_HOVERED] = UI_HOVER_COLOR, [UI_PRESSED] = UI_PRESSED_COLOR,
                [UI_DISABLED] = UI_DISABLED_COLOR, [UI_FOCUSED] = UI_SURFACE_COLOR,
            };
            color = theme->colors[select[state]];
        }
    }
    return fill(draw->graphics, node->bounds, color_multiply(tint, color));
}

static const char *draw_range(const UiDraw *draw, const UiNode *node, const UiTheme *theme, uint32_t tint, bool skinned)
{
    Rect area = ui_content_bounds(node);
    if (!drawable(area)) {
        return NULL;
    }
    double ratio = (node->range.value - node->range.minimum) / (node->range.maximum - node->range.minimum);
    uint32_t accent = color_multiply(tint, theme->colors[UI_ACCENT_COLOR]);
    double height = node->kind == UI_SLIDER ? fmin(area.height, 5) : area.height;
    Rect track = {area.x, area.y + (area.height - height) * 0.5, area.width, height};
    const char *failure = skinned ? NULL : fill(draw->graphics, track, color_multiply(tint, theme->colors[UI_SURFACE_COLOR]));
    if (!failure) {
        track.width *= ratio;
        failure = fill(draw->graphics, track, accent);
    }
    if (!failure && node->kind == UI_SLIDER) {
        double radius = fmin(5, fmin(area.height, area.width) * 0.5);
        double x = area.x + radius + ratio * (area.width - 2 * radius);
        failure = draw_circle(draw->graphics, (Vec2){x, area.y + area.height * 0.5}, radius, true, 1, accent);
    }
    return failure;
}

static uint32_t character_count(Text text)
{
    uint32_t count = 0;
    for (size_t i = 0; i < text.length; ++i) {
        count += ((unsigned char)text.data[i] & 0xc0u) != 0x80u;
    }
    return count;
}

static const char *draw_selection(const UiDraw *draw, const UiNode *node, Vec2 origin, uint32_t accent)
{
    Text selection = ui_selection(node);
    if (!selection.length) {
        return NULL;
    }
    size_t offset = (size_t)(selection.data - node->text.data);
    uint32_t first = character_count((Text){node->text.data, offset});
    uint32_t end = first + character_count(selection);
    const char *failure = NULL;
    for (size_t i = 0; i < node->glyphs.count && !failure; ++i) {
        const TextGlyph *glyph = node->glyphs.glyphs + i;
        if (glyph->through > first && glyph->cluster < end && glyph->advance > 0) {
            Rect box = {origin.x + glyph->x, origin.y + glyph->y - node->glyphs.size,
                        glyph->advance, node->glyphs.size * 1.2};
            failure = fill(draw->graphics, box, color_multiply(accent, UINT32_C(0xffffff70)));
        }
    }
    return failure;
}

static const char *draw_edit_marker(const UiDraw *draw, const UiNode *node, Vec2 origin, uint32_t accent, uint32_t text)
{
    double baseline;
    double x = origin.x + ui_caret_x(node, node->caret, &baseline);
    double height = fmax(node->glyphs.size, 1);
    double y = origin.y + baseline - height;
    const char *failure = fill(draw->graphics, (Rect){x, y, 1, height}, accent);
    if (!failure && node->composition_glyphs.count) {
        Vec2 at = {x + 1, y};
        failure = text_draw_layout(draw->graphics, &node->composition_glyphs, at, text);
        if (!failure) {
            failure = fill(draw->graphics, (Rect){at.x, origin.y + baseline + 1, node->composition_glyphs.width, 1}, accent);
        }
    }
    return failure;
}

static const char *draw_control(const UiDraw *draw, const UiNode *node, const UiTheme *theme, uint32_t tint, bool skinned)
{
    Rect box = node->bounds;
    uint32_t text = color_multiply(tint, theme->colors[UI_TEXT_COLOR]);
    uint32_t accent = color_multiply(tint, theme->colors[UI_ACCENT_COLOR]);
    const char *failure = NULL;
    if (node->kind == UI_CHECKBOX) {
        Rect mark = {box.x + 7, box.y + (box.height - 12) * 0.5, 12, 12};
        failure = draw_rect(draw->graphics, mark, ui_checked(node), 1, accent);
    } else if (node->kind == UI_SLIDER || node->kind == UI_PROGRESSBAR) {
        failure = draw_range(draw, node, theme, tint, skinned);
    } else if (node->kind == UI_OPTIONBUTTON) {
        double mid = box.y + box.height * 0.5;
        double right = box.x + box.width;
        failure = draw_triangle(draw->graphics, (Vec2){right - 16, mid - 2}, (Vec2){right - 8, mid - 2},
                                (Vec2){right - 12, mid + 3}, true, 1, accent);
    }
    if (!failure && ui_is_text_control(node)) {
        Vec2 origin = ui_text_origin(node);
        bool editing = ui_editable(node) && object_handle_equal(draw->focused, node->handle);
        if (editing) {
            failure = draw_selection(draw, node, origin, accent);
        }
        if (!failure) {
            failure = node->text_color_count ?
                text_draw_styled(draw->graphics, &node->glyphs, origin, theme->colors[UI_TEXT_COLOR],
                                 node->text_colors, node->text_color_count, tint, UINT64_MAX, 0, false) :
                text_draw_layout(draw->graphics, &node->glyphs, origin, text);
        }
        if (!failure && editing) {
            failure = draw_edit_marker(draw, node, origin, accent, text);
        }
    }
    return failure;
}

static const char *draw_node(const UiDraw *draw, UiNode *node, UiTheme overrides, uint32_t tint, Rect clip, bool enabled)
{
    if (!node->style.visible || !drawable(clip)) {
        return NULL;
    }
    tint = color_multiply(tint, node->tint);
    enabled &= node->style.enabled;
    ui_merge_colors(&overrides, &node->theme, node->theme.defined);
    UiTheme theme = default_theme;
    ui_merge_colors(&theme, &node->themed_colors, node->themed_colors.defined);
    ui_merge_colors(&theme, &overrides, overrides.defined);
    UiSkinState state = skin_state(draw, node, enabled);
    const UiSkin *skin = ui_effective_skin(node);
    Image *image = NULL;
    if (skin) {
        image = skin->images[state] ? skin->images[state] : skin->images[UI_NORMAL];
    }
    bool own_visible = drawable(ui_intersection(node->bounds, clip));
    const char *failure = own_visible ?
        draw_background(draw, node, &theme, tint, state, image, skin) : NULL;
    Rect content_clip = node->style.clip ? ui_intersection(ui_content_bounds(node), clip) : clip;
    if (!failure && node->style.clip) {
        failure = graphics_set_scissor(draw->graphics, &content_clip);
    }
    if (!failure && own_visible && drawable(content_clip)) {
        failure = draw_control(draw, node, &theme, tint, image != NULL);
    }
    if (!failure && drawable(content_clip)) {
        if (!ui_paint_order(node)) {
            failure = "out of memory ordering UI layers";
        }
        for (size_t i = 0; i < node->child_count && !failure; ++i) {
            failure = draw_node(draw, node->paint[i].node, overrides, tint, content_clip, enabled);
        }
    }
    if (node->style.clip) {
        const char *restored = graphics_set_scissor(draw->graphics, &clip);
        failure = failure ? failure : restored;
    }
    if (!failure && own_visible && enabled && object_handle_equal(node->handle, draw->focused)) {
        failure = draw_rect(draw->graphics, node->bounds, false, 1, color_multiply(tint, theme.colors[UI_FOCUS_COLOR]));
    }
    return failure;
}

const char *ui_draw(UiNode *root, Graphics *graphics, ObjectHandle focused, ObjectHandle hovered, ObjectHandle pressed)
{
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return "UI drawing requires a window or canvas target";
    }
    Rect previous;
    bool clipped = graphics_scissor(graphics, &previous);
    Rect clip = clipped ? previous : (Rect){0, 0, size.x, size.y};
    UiDraw draw = {graphics, focused, hovered, pressed};
    const char *failure = draw_node(&draw, root, (UiTheme){0}, UINT32_MAX, clip, true);
    const char *restored = graphics_set_scissor(graphics, clipped ? &previous : NULL);
    return failure ? failure : restored;
}
