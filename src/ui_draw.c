#include "ui_internal.h"
#include "animation.h"
#include "ui_input.h"
#include "camera.h"
#include "draw_geometry.h"
#include "game_value.h"
#include "text_draw.h"

#include <math.h>

typedef struct {
    Graphics *graphics;
    ObjectHandle focused;
    ObjectHandle hovered;
    ObjectHandle pressed;
    const UiNode *focused_overlay;
    const UiNode *chrome_hover;
    UiPart chrome_hover_part;
    const UiInteraction *interaction;
    Vec2 offset;
    int64_t preview_item;
    bool preview_collection;
} UiDraw;

static bool draw_scissor(const UiDraw *draw, Rect *rect)
{
    if (!graphics_scissor(draw->graphics, rect)) return false;
    rect->x -= draw->offset.x;
    rect->y -= draw->offset.y;
    return true;
}

static const char *set_draw_scissor(const UiDraw *draw, const Rect *rect)
{
    if (!rect) return graphics_set_scissor(draw->graphics, NULL);
    Rect screen = *rect;
    screen.x += draw->offset.x;
    screen.y += draw->offset.y;
    return graphics_set_scissor(draw->graphics, &screen);
}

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

static bool pointer_in_draw_bounds(const UiDraw *draw, Rect bounds, Rect clip)
{
    return draw->interaction && !draw->interaction->pointer_outside &&
           ui_contains_point(bounds, draw->interaction->pointer) &&
           ui_contains_point(clip, draw->interaction->pointer);
}

static UiSkinState skin_state(const UiDraw *draw, const UiNode *node, Rect clip, bool enabled)
{
    if (!enabled) {
        return UI_DISABLED;
    }
    if (object_handle_equal(node->handle, draw->pressed)) {
        return UI_PRESSED;
    }
    if (object_handle_equal(node->handle, draw->hovered) &&
        (!draw->interaction || pointer_in_draw_bounds(draw, node->bounds, clip))) {
        return UI_HOVERED;
    }
    return object_handle_equal(node->handle, draw->focused) ? UI_FOCUSED : UI_NORMAL;
}

static const char *fill(Graphics *graphics, Rect rect, uint32_t color)
{
    return drawable(rect) && (color & 255u) ? draw_rect(graphics, rect, true, 1, color) : NULL;
}

static const UiPartRule *part_rule(const UiNode *node, UiPart part, UiPartState state, UiPartState fallback)
{
    return (node->node_overrides && node->node_overrides->rules) || node->has_themed_parts ?
        ui_part_rule(node, part, state, fallback) : NULL;
}

static const char *paint_part(Graphics *graphics, Rect box, const UiPartRule *rule, uint32_t tint)
{
    if (!drawable(box)) {
        return NULL;
    }
    uint32_t color = color_multiply(tint, rule->color);
    if (!rule->image) {
        return fill(graphics, box, color);
    }
    TextureSource source = {.image = rule->image};
    if (rule->patch.source[2]) {
        PatchDraw options = {.bounds = box, .tint = color};
        return graphics_draw_ninepatch(graphics, source, ninepatch_geometry(rule->patch), &options);
    }
    ImageView view = image_view(rule->image);
    SpriteDraw options = {.position = {box.x, box.y}, .scale = {box.width / view.width, box.height / view.height},
                          .tint = color};
    return graphics_blit_image(graphics, rule->image, &options);
}

static const char *part_box(const UiDraw *draw, const UiNode *node, Rect box, UiPart part,
                            UiPartState state, uint32_t tint, uint32_t fallback)
{
    const UiPartRule *rule = part_rule(node, part, state, UI_PART_NORMAL);
    return rule ? paint_part(draw->graphics, box, rule, tint) : fill(draw->graphics, box, fallback);
}

static UiPartState chrome_state(const UiDraw *draw, const UiNode *node, UiPart part, UiPartState fallback)
{
    const UiInteraction *interaction = draw->interaction;
    if (!interaction) return fallback;
    const UiOverlayCapture *capture = &interaction->overlay_capture;
    if (capture->part == part && object_handle_equal(capture->node, node->handle)) return UI_PART_PRESSED;
    if (draw->chrome_hover == node && draw->chrome_hover_part == part)
        return UI_PART_HOVERED;
    return fallback;
}

static const char *draw_window_frame(const UiDraw *draw, Rect box, const UiPartRule *rule, uint32_t tint)
{
    if (rule->image) return paint_part(draw->graphics, box, rule, tint);
    uint32_t color = color_multiply(tint, rule->color);
    return (color & 255u) ? draw_rect(draw->graphics, box, false, 1, color) : NULL;
}

static const char *draw_window_grip(const UiDraw *draw, const UiNode *node, uint32_t tint, uint32_t color)
{
    Rect grip = ui_window_grip(node);
    if (!drawable(grip)) return NULL;
    UiPartState state = chrome_state(draw, node, UI_PART_RESIZE, UI_PART_NORMAL);
    const UiPartRule *rule = part_rule(node, UI_PART_RESIZE, state, UI_PART_NORMAL);
    if (rule) return paint_part(draw->graphics, grip, rule, tint);
    double x = grip.x + grip.width - 2, y = grip.y + grip.height - 2;
    const char *failure = NULL;
    for (double length = 4; length + 2 < grip.width && !failure; length += 4)
        failure = draw_line(draw->graphics, (Vec2){x - length, y}, (Vec2){x, y - length}, 1, color);
    return failure;
}

static const char *draw_image_mode(Graphics *graphics, Rect box, Image *image, UiImageMode mode, uint32_t tint)
{
    if (!drawable(box)) return NULL;
    ImageView view = image_view(image);
    if (mode == UI_IMAGE_STRETCH) {
        SpriteDraw options = {.position = {box.x, box.y}, .scale = {box.width / view.width, box.height / view.height},
                              .tint = tint};
        return graphics_blit_image(graphics, image, &options);
    }
    Rect source = {0, 0, view.width, view.height};
    if (mode == UI_IMAGE_TILE) {
        Ninepatch patch = {.source = source, .center = PATCH_TILE};
        PatchDraw draw = {.bounds = box, .tint = tint};
        return graphics_draw_ninepatch(graphics, (TextureSource){.image = image}, patch, &draw);
    }
    double fit_x = box.width / source.width, fit_y = box.height / source.height;
    double scale = mode == UI_IMAGE_CENTER ? 1 : mode == UI_IMAGE_FIT ? fmin(fit_x, fit_y) : fmax(fit_x, fit_y);
    source.width = fmin(source.width, box.width / scale);
    source.height = fmin(source.height, box.height / scale);
    source.x = (view.width - source.width) * 0.5;
    source.y = (view.height - source.height) * 0.5;
    SpriteDraw draw = {
        .position = {box.x + (box.width - source.width * scale) * 0.5,
                     box.y + (box.height - source.height * scale) * 0.5},
        .scale = {scale, scale}, .region = source, .has_region = true, .tint = tint,
    };
    return graphics_blit_image(graphics, image, &draw);
}

static const char *skin_image(Graphics *graphics, Rect box, Rect display, Image *image,
                              const UiSkin *skin, UiImageMode mode, uint32_t tint)
{
    if (!drawable(box)) return NULL;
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
    return draw_image_mode(graphics, display, image, mode, tint);
}

static Rect image_display(const UiNode *node, UiImageMode mode)
{
    return (node->kind == UI_IMAGE || node->kind == UI_ANIMATEDIMAGE) && mode != UI_IMAGE_STRETCH ?
           ui_content_bounds(node) : node->bounds;
}

static const char *draw_background(const UiDraw *draw, const UiNode *node, const UiTheme *theme,
                                   uint32_t tint, UiSkinState state, Image *image, const UiSkin *skin, const UiPartRule *part)
{
    if (part || image) {
        UiImageMode mode = node->node_overrides ? node->node_overrides->image_mode : UI_IMAGE_STRETCH;
        Rect display = image_display(node, mode);
        if (!part) return skin_image(draw->graphics, node->bounds, display, image, skin, mode, tint);
        if (mode != UI_IMAGE_STRETCH && part->image && !part->patch.source[2])
            return draw_image_mode(draw->graphics, display, part->image, mode, color_multiply(tint, part->color));
        return paint_part(draw->graphics, node->bounds, part, tint);
    }
    uint32_t color = node->background;
    if (!node->has_background) {
        if (theme->defined & (1u << UI_BACKGROUND_COLOR)) {
            color = theme->colors[UI_BACKGROUND_COLOR];
        } else if (node->kind == UI_MENUBAR) {
            color = theme->colors[UI_SURFACE_COLOR];
        } else if (node->kind == UI_MENUITEM) {
            if (state == UI_PRESSED) color = theme->colors[UI_PRESSED_COLOR];
            else if (state == UI_HOVERED || state == UI_FOCUSED || ui_overlay_open(ui_submenu(node)))
                color = theme->colors[UI_HOVER_COLOR];
        } else if (node->kind == UI_BUTTON || node->kind == UI_TEXTUREBUTTON ||
                   ui_boolean_kind(node->kind) || node->kind == UI_TEXTBOX ||
                   node->kind == UI_TEXTAREA || node->kind == UI_OPTIONBUTTON || node->kind == UI_MENUBUTTON ||
                   node->kind == UI_SPINBOX || ui_color_kind(node->kind)) {
            static const UiThemeColor select[UI_SKIN_COUNT] = {
                [UI_NORMAL] = UI_SURFACE_COLOR, [UI_HOVERED] = UI_HOVER_COLOR, [UI_PRESSED] = UI_PRESSED_COLOR,
                [UI_DISABLED] = UI_DISABLED_COLOR, [UI_FOCUSED] = UI_SURFACE_COLOR,
            };
            color = theme->colors[select[state]];
        }
    }
    return fill(draw->graphics, node->bounds, tint == UINT32_MAX ? color : color_multiply(tint, color));
}

typedef struct {
    UiPartState track, thumb;
} UiRangePaintStates;

static const char *draw_range_parts(const UiDraw *draw, const UiNode *node, UiRangeGeometry geometry, UiRangePaintStates states,
                                    uint32_t tint, uint32_t track, uint32_t accent, bool slider, bool scrollbar)
{
    const char *failure = part_box(draw, node, geometry.track, UI_PART_TRACK, states.track, tint, track);
    if (!failure) {
        failure = part_box(draw, node, geometry.fill, UI_PART_FILL, states.track, tint, scrollbar ? 0 : accent);
    }
    if (!failure && (slider || scrollbar) && drawable(geometry.thumb)) {
        Rect box = geometry.thumb;
        const UiPartRule *thumb = part_rule(node, UI_PART_THUMB, states.thumb, UI_PART_NORMAL);
        if (thumb) {
            failure = paint_part(draw->graphics, box, thumb, tint);
        } else if (slider) {
            double radius = box.width * 0.5;
            failure = draw_circle(draw->graphics, (Vec2){box.x + radius, box.y + radius}, radius, true, 1, accent);
        } else {
            failure = fill(draw->graphics, box, accent);
        }
    }
    return failure;
}

static bool range_pointer_over(const UiDraw *draw, const UiNode *node, Rect clip)
{
    const UiInteraction *interaction = draw->interaction;
    if (!interaction) return false;
    bool over = interaction->pointer_present ? object_handle_equal(draw->hovered, node->handle) :
                interaction->touch && object_handle_equal(draw->pressed, node->handle);
    return over && pointer_in_draw_bounds(draw, node->bounds, clip);
}

static UiPart range_pointer_capture(const UiDraw *draw, const UiNode *node)
{
    return draw->interaction && object_handle_equal(draw->pressed, node->handle) ?
           draw->interaction->range_capture : UI_PART_COUNT;
}

static UiPartState resting_part_state(const UiDraw *draw, const UiNode *node, UiPartState state)
{
    if (state == UI_PART_DISABLED) return state;
    return object_handle_equal(draw->focused, node->handle) ? UI_PART_FOCUSED : UI_PART_NORMAL;
}

static UiPartState range_part_state(UiPart part, UiPart hovered, UiPart captured, UiPartState resting)
{
    if (resting == UI_PART_DISABLED) return resting;
    if (part == captured && (part == hovered || part == UI_PART_TRACK || part == UI_PART_THUMB))
        return UI_PART_PRESSED;
    return part == hovered ? UI_PART_HOVERED : resting;
}

static UiRangePaintStates range_part_states(UiPart hovered, UiPart captured, UiPartState resting)
{
    return (UiRangePaintStates){range_part_state(UI_PART_TRACK, hovered, captured, resting),
                               range_part_state(UI_PART_THUMB, hovered, captured, resting)};
}

static const char *draw_scrollbar_arrow(const UiDraw *draw, const UiNode *node, Rect box,
                                        const UiRangeGeometry *geometry, int direction, const UiTheme *theme,
                                        uint32_t tint, UiPartState resting, UiPart hovered, UiPart captured)
{
    if (!drawable(box)) return NULL;
    UiPart part = direction < 0 ? UI_PART_DECREMENT : UI_PART_INCREMENT;
    UiPartState arrow_state = range_part_state(part, hovered, captured, resting);
    const UiPartRule *rule = part_rule(node, part, arrow_state, UI_PART_NORMAL);
    if (rule) return paint_part(draw->graphics, box, rule, tint);
    UiThemeColor surface = arrow_state == UI_PART_DISABLED ? UI_DISABLED_COLOR :
                           arrow_state == UI_PART_PRESSED ? UI_PRESSED_COLOR :
                           arrow_state == UI_PART_HOVERED ? UI_HOVER_COLOR : UI_SURFACE_COLOR;
    const char *failure = fill(draw->graphics, box, color_multiply(tint, theme->colors[surface]));
    if (failure) return failure;
    double axis = geometry->reverse ? -direction : direction;
    double x = box.x + box.width * 0.5, y = box.y + box.height * 0.5;
    double radius = fmin(box.width, box.height) * 0.24;
    Vec2 a = geometry->horizontal ? (Vec2){x + axis * radius, y} : (Vec2){x, y + axis * radius};
    Vec2 b = geometry->horizontal ? (Vec2){x - axis * radius, y - radius} : (Vec2){x - radius, y - axis * radius};
    Vec2 c = geometry->horizontal ? (Vec2){x - axis * radius, y + radius} : (Vec2){x + radius, y - axis * radius};
    return draw_triangle(draw->graphics, a, b, c, true, 1, color_multiply(tint, theme->colors[UI_TEXT_COLOR]));
}

static const char *draw_range(const UiDraw *draw, const UiNode *node, const UiTheme *theme, uint32_t tint,
                              UiPartState state, bool skinned, Rect clip)
{
    if (!drawable(ui_content_bounds(node))) return NULL;
    UiRangeGeometry geometry = ui_range_geometry(node);
    bool scrollbar = ui_scrollbar_kind(node->kind);
    bool slider = ui_slider_kind(node->kind);
    UiRangePaintStates states = {state, state};
    UiPart hovered = UI_PART_COUNT;
    UiPart captured = UI_PART_COUNT;
    UiPartState resting = state;
    if ((slider || scrollbar) && (state == UI_PART_HOVERED || state == UI_PART_PRESSED) && draw->interaction) {
        captured = range_pointer_capture(draw, node);
        if (range_pointer_over(draw, node, clip)) {
            UiPart hit = ui_range_part_at(&geometry, draw->interaction->pointer);
            if (draw->interaction->pointer_present || hit == captured) hovered = hit;
        }
        resting = resting_part_state(draw, node, state);
        states = range_part_states(hovered, captured, resting);
    }
    const char *failure = draw_range_parts(draw, node, geometry, states, tint,
                                           skinned ? 0 : color_multiply(tint, theme->colors[UI_SURFACE_COLOR]),
                                           color_multiply(tint, theme->colors[UI_ACCENT_COLOR]), slider, scrollbar);
    if (!failure && geometry.button_length > 0)
        failure = draw_scrollbar_arrow(draw, node, ui_scrollbar_button(&geometry, false), &geometry, -1,
                                       theme, tint, resting, hovered, captured);
    if (!failure && geometry.button_length > 0)
        failure = draw_scrollbar_arrow(draw, node, ui_scrollbar_button(&geometry, true), &geometry, 1,
                                       theme, tint, resting, hovered, captured);
    return failure;
}

static const char *draw_swatch(const UiDraw *draw, const UiNode *node, Rect bounds, UiPartState state, uint32_t tint)
{
    if (!drawable(bounds)) return NULL;
    uint32_t color = ui_color(node);
    const UiPartRule *rule = part_rule(node, UI_PART_SWATCH, state, UI_PART_NORMAL);
    const char *failure = rule ? paint_part(draw->graphics, bounds, rule, tint) : NULL;
    if (!rule && (color & 255u) < 255) {
        failure = fill(draw->graphics, bounds, color_multiply(tint, 0x999999ff));
        double width = bounds.width * 0.5, height = bounds.height * 0.5;
        if (ui_picker_has_modes(node) && bounds.width > bounds.height * 2) {
            width = fmax(6, height);
            for (double x = 0; x < bounds.width && !failure; x += width) {
                unsigned i = (unsigned)(x / width);
                Rect cell = {bounds.x + x, bounds.y + (i % 2) * height, fmin(width, bounds.width - x), height};
                failure = fill(draw->graphics, cell, color_multiply(tint, 0xddddddff));
            }
        } else {
            for (unsigned i = 0; i < 2 && !failure; ++i) {
                Rect cell = {bounds.x + i * width, bounds.y + i * height, width, height};
                failure = fill(draw->graphics, cell, color_multiply(tint, 0xddddddff));
            }
        }
    }
    if (failure) return failure;
    uint32_t sample = color_multiply(tint, color);
    return part_box(draw, node, bounds, UI_PART_SWATCH_COLOR, state, sample, sample);
}

static const char *draw_picker_field(const UiDraw *draw, const UiNode *node, Rect box, unsigned field,
                                     const UiTheme *theme, uint32_t tint, UiPartState state)
{
    if (!drawable(box)) return NULL;
    UiColorPicker *picker = node->node_overrides->color_picker;
    bool editing = picker->entry_field == field;
    bool hex = field == UI_PICKER_HEX;
    bool prefixed = !hex && !picker->shared_mode;
    uint32_t text = color_multiply(tint, theme->colors[UI_TEXT_COLOR]);
    uint32_t surface = color_multiply(tint, theme->colors[UI_SURFACE_COLOR]);
    uint32_t border = color_multiply(tint, editing ? (picker->entry_invalid ? 0xdb6464ffu : theme->colors[UI_FOCUS_COLOR]) :
                                                    theme->colors[UI_HOVER_COLOR]);
    Rect prior;
    bool has_clip = draw_scissor(draw, &prior);
    Rect clip = has_clip ? ui_intersection(box, prior) : box;
    if (!drawable(clip)) return NULL;
    const char *failure = set_draw_scissor(draw, &clip);
    Rect frame = {box.x + 2, box.y + 2, fmax(0, box.width - 4), fmax(0, box.height - 4)};
    if (!failure) failure = fill(draw->graphics, frame, surface);
    if (!failure) failure = draw_rect(draw->graphics, frame, false, 1, border);
    const TextLayout *label = NULL;
    if (!failure) failure = ui_picker_label(node, field - 1, &label);
    if (!failure && label && label->size && (!editing || prefixed)) {
        Rect label_clip = clip;
        if (editing) label_clip.width = fmax(0, fmin(label_clip.x + label_clip.width, box.x + 17) - label_clip.x);
        if (drawable(label_clip)) failure = text_draw_layout_clipped(draw->graphics, label,
            (Vec2){box.x + 4, box.y + (box.height - label->height) * 0.5}, text, &label_clip);
    }
    if (!failure && editing) failure = ui_picker_entry_layout(picker);
    if (!failure && editing && picker->entry_layout.size) {
        const TextLayout *layout = &picker->entry_layout;
        Vec2 origin = {box.x + (prefixed ? 18 : 4), box.y + (box.height - layout->height) * 0.5};
        clip.x = fmax(clip.x, origin.x);
        clip.width = fmax(0, fmin(box.x + box.width, has_clip ? prior.x + prior.width : box.x + box.width) - clip.x);
        if (drawable(clip)) {
            failure = set_draw_scissor(draw, &clip);
            double anchor = origin.x + ui_picker_entry_position(picker, picker->entry_anchor);
            double caret = origin.x + ui_picker_entry_position(picker, picker->entry_caret);
            if (!failure && anchor != caret) failure = fill(draw->graphics,
                (Rect){fmin(anchor, caret), origin.y, fabs(anchor - caret), layout->height},
                color_multiply(tint, theme->colors[UI_ACCENT_COLOR]));
            if (!failure) failure = text_draw_layout(draw->graphics, layout, origin, text);
            if (!failure && state != UI_PART_DISABLED) failure = fill(draw->graphics,
                (Rect){caret, origin.y, 1, layout->height}, text);
        }
    }
    const char *restored = set_draw_scissor(draw, has_clip ? &prior : NULL);
    return failure ? failure : restored;
}

static const char *draw_picker(const UiDraw *draw, const UiNode *node, Rect bounds, Rect clip, const UiTheme *theme,
                               uint32_t tint, UiPartState state)
{
    ui_picker_sync_mode((UiNode *)node);
    UiPickerGeometry layout = ui_picker_geometry(node, bounds);
    const char *failure = draw_swatch(draw, node, layout.swatch, state, tint);
    if (!failure) failure = draw_picker_field(draw, node, layout.fields[UI_COLOR_CHANNELS], UI_PICKER_HEX, theme, tint, state);
    const UiColorPicker *picker = node->node_overrides->color_picker;
    bool focused = object_handle_equal(node->handle, draw->focused);
    const UiInteraction *interaction = draw->interaction;
    bool pointer = interaction && interaction->pointer_present &&
                   (node->kind == UI_COLORPICKERBUTTON || object_handle_equal(node->handle, draw->hovered)) &&
                   pointer_in_draw_bounds(draw, bounds, clip);
    bool modes = ui_picker_has_modes(node);
    if (modes) {
        uint32_t ink = color_multiply(tint, theme->colors[UI_TEXT_COLOR]);
        for (unsigned i = 0; i < UI_PICKER_MODE_COUNT && !failure; ++i) {
            Rect tab = layout.modes[i];
            bool selected = i == (unsigned)ui_picker_mode(node);
            bool hovered = pointer && ui_contains_point(tab, interaction->pointer);
            UiPartState tab_state = state == UI_PART_DISABLED ? state : selected ? UI_PART_FOCUSED :
                                    hovered ? UI_PART_HOVERED : UI_PART_NORMAL;
            failure = part_box(draw, node, tab, UI_PART_ITEM, tab_state, tint,
                               selected ? color_multiply(tint, theme->colors[UI_HOVER_COLOR]) : 0);
            const TextLayout *label;
            if (!failure) failure = ui_picker_mode_label(node, (UiPickerMode)i, &label);
            if (!failure && label && label->size) failure = text_draw_layout_clipped(draw->graphics, label,
                (Vec2){tab.x + (tab.width - label->width) * 0.5, tab.y + (tab.height - label->height) * 0.5}, ink, &tab);
        }
    }
    const uint32_t channels[] = {0xff6b68ff, 0x63d994ff, 0x78aaffff, 0xe8ebf4ff};
    for (unsigned i = 0; i < UI_COLOR_CHANNELS && !failure; ++i) {
        Rect row = layout.rows[i];
        Rect area = layout.tracks[i];
        bool active = focused && i == picker->active && state != UI_PART_DISABLED;
        bool captured = interaction && interaction->color_capture == i + 1 && state == UI_PART_PRESSED;
        bool hovered = pointer && ui_contains_point(row, interaction->pointer);
        UiPartState row_state = state == UI_PART_DISABLED ? state : captured ? UI_PART_PRESSED :
                               hovered ? UI_PART_HOVERED : active ? UI_PART_FOCUSED : UI_PART_NORMAL;
        failure = part_box(draw, node, row, UI_PART_ITEM, row_state, tint,
                           active ? color_multiply(tint, theme->colors[UI_HOVER_COLOR]) : 0);
        UiRange range = {.maximum = ui_picker_maximum(node, i), .value = ui_picker_component(node, i)};
        if (!failure && modes) {
            const TextLayout *label;
            Rect caption = layout.captions[i];
            failure = ui_picker_caption(node, i, &label);
            if (!failure && label && label->size) failure = text_draw_layout_clipped(draw->graphics, label,
                (Vec2){caption.x + 2, caption.y + (caption.height - label->height) * 0.5},
                color_multiply(tint, theme->colors[UI_TEXT_COLOR]), &caption);
        }
        if (!failure && drawable(area)) {
            UiRangeGeometry geometry = ui_range_box(area, range, (UiRangeStyle){0}, UI_SLIDER);
            UiPart hovered_part = hovered && ui_contains_point(area, interaction->pointer) ?
                                  ui_range_part_at(&geometry, interaction->pointer) : UI_PART_COUNT;
            UiPart captured_part = captured ? interaction->range_capture : UI_PART_COUNT;
            UiPartState resting = state == UI_PART_DISABLED ? state : active ? UI_PART_FOCUSED : UI_PART_NORMAL;
            uint32_t accent = row_state == UI_PART_DISABLED ? theme->colors[UI_DISABLED_COLOR] :
                              ui_picker_mode(node) >= UI_PICKER_HSV ? theme->colors[UI_ACCENT_COLOR] : channels[i];
            failure = draw_range_parts(draw, node, geometry, range_part_states(hovered_part, captured_part, resting), tint,
                                       color_multiply(tint, theme->colors[UI_PRESSED_COLOR]),
                                       color_multiply(tint, accent), true, false);
        }
        if (!failure) failure = draw_picker_field(draw, node, layout.fields[i], i + 1,
                                                   theme, tint, row_state);
    }
    return failure;
}

static const char *paint_text_span(const UiDraw *draw, Rect span, Vec2 origin, const UiPartRule *part,
                                   uint32_t tint, uint32_t fallback)
{
    span.x += origin.x;
    span.y += origin.y;
    return part ? paint_part(draw->graphics, span, part, tint) : fill(draw->graphics, span, fallback);
}

static const char *merge_text_span(const UiDraw *draw, Rect *span, Rect next, Vec2 origin,
                                   const UiPartRule *part, uint32_t tint, uint32_t fallback)
{
    if (span->width > 0) {
        double right = span->x + span->width;
        double next_right = next.x + next.width;
        if (span->y == next.y && next.x <= right + 1e-7 && next_right >= span->x - 1e-7) {
            span->x = fmin(span->x, next.x);
            span->width = fmax(right, next_right) - span->x;
            return NULL;
        }
        const char *failure = paint_text_span(draw, *span, origin, part, tint, fallback);
        if (failure) return failure;
    }
    *span = next;
    return NULL;
}

static Rect glyph_selection_span(const TextCaretStop *a, const TextCaretStop *b, Text text,
                                size_t first, size_t end, double y, double height)
{
    if (a->position.y != b->position.y || a->position.x == b->position.x || a->offset == b->offset)
        return (Rect){0};
    const TextCaretStop *start = a->offset < b->offset ? a : b;
    const TextCaretStop *finish = a->offset < b->offset ? b : a;
    size_t low = start->offset, high = finish->offset;
    if (high <= first || low >= end) return (Rect){0};
    double from = start->position.x, to = finish->position.x;
    if (low < first || high > end) {
        // Native IME clauses can start or end inside a grapheme.
        double unit = (to - from) / ui_text_clusters((Text){text.data + low, high - low});
        if (high > end) to = from + unit * ui_text_clusters((Text){text.data + low, end - low});
        if (low < first) from += unit * ui_text_clusters((Text){text.data + low, first - low});
    }
    return (Rect){fmin(from, to), y, fabs(to - from), height};
}

static bool selected_line_break(const TextCaretMap *carets, size_t at, size_t first, size_t end)
{
    const TextCaretStop *edge = &carets->stops[at];
    bool rtl = edge->paragraph_rtl;
    for (size_t i = at; i < carets->count; i = rtl ? i + 1 : i - 1) {
        const TextCaretStop *stop = &carets->stops[i];
        if (stop->position.y != edge->position.y) break;
        if (stop->break_bytes) return stop->offset < end && (size_t)stop->offset + stop->break_bytes > first;
        if (!rtl && !i) break;
    }
    return false;
}

static Rect line_break_span(const UiNode *node, const TextCaretStop *edge, Vec2 origin, double size,
                            double y, double height)
{
    Rect content = ui_content_bounds(node);
    double width = fmin(content.width, fmax(1, size * 0.25));
    double left = content.x - origin.x;
    double right = left + content.width;
    double x = edge->position.x;
    double start = edge->paragraph_rtl ? x - width : x;
    // Keep a break at the content edge visible and leave scrolled-off breaks outside the clip.
    if (x >= left && x <= right) start = fmax(left, fmin(right - width, start));
    return (Rect){start, y, width, height};
}

static const char *draw_text_span(const UiDraw *draw, const UiNode *node, Vec2 origin, Text text, Text range,
                                  UiPart component, uint32_t tint, uint32_t fallback)
{
    if (!range.length) return NULL;
    size_t first = (size_t)(range.data - text.data), end = first + range.length;
    const TextLayout *layout = ui_display_glyphs(node);
    const TextCaretMap *carets = ui_display_carets(node);
    bool underline = component == UI_PART_COMPOSITION;
    const UiPartRule *part = part_rule(node, component, underline ? UI_PART_FOCUSED : UI_PART_SELECTED, UI_PART_FOCUSED);
    double height = underline ? ui_part_line_thickness(part, true) : layout->size * 1.2;
    const char *failure = NULL;
    Rect span = {0};
    for (size_t i = 0; i < carets->count && !failure; ++i) {
        const TextCaretStop *stop = &carets->stops[i];
        double y = stop->position.y + (underline ? 1 : -layout->size);
        if (i) {
            Rect next = glyph_selection_span(stop - 1, stop, text, first, end, y, height);
            if (next.width > 0) failure = merge_text_span(draw, &span, next, origin, part, tint, fallback);
        }
        if (!failure && stop->break_edge && selected_line_break(carets, i, first, end)) {
            Rect next = line_break_span(node, stop, origin, layout->size, y, height);
            if (next.width > 0) failure = merge_text_span(draw, &span, next, origin, part, tint, fallback);
        }
    }
    return failure || span.width <= 0 ? failure : paint_text_span(draw, span, origin, part, tint, fallback);
}

static const char *draw_selection(const UiDraw *draw, const UiNode *node, Vec2 origin, uint32_t tint, uint32_t accent)
{
    const UiComposition *composition = ui_composition(node);
    const TextLayout *layout = ui_display_glyphs(node);
    Text text, range;
    if (layout != &node->glyphs) {
        text = composition->preview;
        range = (Text){text.data + composition->first + composition->cursor,
                       composition->selection_end - composition->cursor};
    } else {
        text = node->text;
        range = ui_selection(node);
    }
    return draw_text_span(draw, node, origin, text, range, UI_PART_SELECTION, tint,
                          color_multiply(accent, UINT32_C(0xffffff70)));
}

static const char *draw_edit_marker(const UiDraw *draw, const UiNode *node, Vec2 origin, Rect box,
                                    const UiPartRule *caret, uint32_t tint, uint32_t accent)
{
    const TextLayout *layout = ui_display_glyphs(node);
    const char *failure = caret ? paint_part(draw->graphics, box, caret, tint) : fill(draw->graphics, box, accent);
    if (!failure && layout != &node->glyphs) {
        const UiComposition *composition = ui_composition(node);
        Text range = {composition->preview.data + composition->first, composition->text.length};
        failure = draw_text_span(draw, node, origin, composition->preview, range, UI_PART_COMPOSITION, tint, accent);
    }
    return failure;
}

static const char *draw_tree_expander(const UiDraw *draw, const UiNode *node, Rect marker, UiPartState state,
                                      bool expanded, uint32_t tint, uint32_t fallback)
{
    UiPartState value = expanded ? UI_PART_CHECKED : UI_PART_UNCHECKED;
    const UiPartRule *rule = part_rule(node, UI_PART_EXPANDER, state == UI_PART_NORMAL ? value : state, value);
    if (rule) return paint_part(draw->graphics, marker, rule, tint);
    double x = marker.x + marker.width * 0.5, y = marker.y + marker.height * 0.5;
    double radius = fmin(4, fmin(marker.width, marker.height) * 0.5);
    Vec2 a = {x - radius, y - radius};
    Vec2 b = expanded ? (Vec2){x + radius, y - radius} : (Vec2){x - radius, y + radius};
    Vec2 c = expanded ? (Vec2){x, y + radius} : (Vec2){x + radius, y};
    return draw_triangle(draw->graphics, a, b, c, true, 1, fallback);
}

static const char *draw_tree_connector(const UiDraw *draw, const UiNode *node, Rect row, Rect marker,
                                       const UiTreeLink *link, UiPartState state, UiPartState value,
                                       uint32_t tint, uint32_t fallback)
{
    if (!link->depth) return NULL;
    Rect parent = ui_tree_marker(row, link->depth - 1);
    double left = parent.x + parent.width * 0.5;
    double right = marker.x + marker.width * 0.5;
    if (right <= left) return NULL;

    const UiPartRule *rule = part_rule(node, UI_PART_CONNECTOR, state, value);
    double span = right - left;
    double stroke = fmin(rule ? marker.width * 0.25 : 1, fmin(row.height, span));
    bool textured = rule && rule->image;
    double stem_width = textured ? fmin(ui_part_line_thickness(rule, false), span) : stroke;
    double branch_height = textured ? fmin(ui_part_line_thickness(rule, true), row.height) : stroke;
    double mid = row.y + row.height * 0.5;
    double bottom = link->next == SIZE_MAX ? mid + branch_height * 0.5 : row.y + row.height;
    Rect stem = {left - stem_width * 0.5, row.y, stem_width, bottom - row.y};
    Rect branch = {left + stem_width * 0.5, mid - branch_height * 0.5, span - stem_width * 0.5, branch_height};
    const char *failure = rule ? paint_part(draw->graphics, stem, rule, tint) :
                                 fill(draw->graphics, stem, fallback);
    if (!failure) failure = rule ? paint_part(draw->graphics, branch, rule, tint) :
                                  fill(draw->graphics, branch, fallback);
    return failure;
}

static const char *draw_node(const UiDraw *draw, UiNode *node, UiTheme overrides, uint32_t tint, Rect clip, bool enabled);

static const char *draw_collection(const UiDraw *draw, UiNode *node, const UiTheme *theme, UiTheme overrides,
                                   Rect clip, uint32_t tint, bool enabled)
{
    UiCollection *collection = node->node_overrides->collection;
    bool preview = draw->preview_collection;
    size_t preview_index = preview ? ui_collection_item_index(node, draw->preview_item) : SIZE_MAX;
    size_t preview_row = ui_collection_row(collection, preview_index);
    Rect area = preview ? ui_collection_rect(node, preview_row == SIZE_MAX ? 0 : preview_row) : ui_content_bounds(node);
    Rect visible = ui_intersection(area, clip);
    size_t first, end;
    if (preview) {
        if (preview_index == SIZE_MAX || !drawable(visible)) return NULL;
        first = preview_row == SIZE_MAX ? 0 : preview_row;
        end = first + 1;
    } else {
        ui_collection_range(node, visible, &first, &end);
    }
    if (first == end) return NULL;
    bool focused = object_handle_equal(draw->focused, node->handle);
    size_t hovered_item = SIZE_MAX;
    if (object_handle_equal(draw->hovered, node->handle)) {
        // Scroll and item changes can move cells after the input hit test.
        if (!draw->interaction) hovered_item = collection->hovered;
        else if (ui_contains_point(visible, draw->interaction->pointer))
            hovered_item = ui_collection_at(node, draw->interaction->pointer);
    }
    bool pressed = object_handle_equal(draw->pressed, node->handle);
    Rect prior;
    bool has_clip = draw_scissor(draw, &prior);
    const char *failure = set_draw_scissor(draw, &visible);
    bool custom = !preview && ui_item_factory(node).kind != VALUE_NIL;
    size_t position = custom ? ui_next_item_row(node, SIZE_MAX) : first;
    for (; position < end && !failure; position = custom ? ui_next_item_row(node, position) : position + 1) {
        size_t i = preview ? preview_index : ui_collection_index(collection, position);
        Rect row = ui_collection_rect(node, position);
        Rect item_clip = ui_intersection(row, visible);
        if (!drawable(item_clip)) continue;
        UiNode *content = preview && preview_row == SIZE_MAX ? NULL : ui_item_row_node(node, position);
        // Flat templates share the background's cell. Tree templates begin after the branch gutter.
        bool shared_clip = content && !collection->tree;
        if (shared_clip) {
            failure = set_draw_scissor(draw, &item_clip);
            if (failure) break;
        }
        UiItem *item = &collection->items[i];
        UiPartState value = item->selected ? UI_PART_SELECTED : UI_PART_NORMAL;
        bool captured = pressed && (draw->interaction ? item->id == draw->interaction->pressed_item : i == collection->active);
        UiPartState resting = !enabled || item->disabled ? UI_PART_DISABLED :
                              focused && i == collection->active ? UI_PART_FOCUSED : value;
        bool item_hovered = resting != UI_PART_DISABLED && i == hovered_item;
        UiPartState state = item_hovered ? (captured ? UI_PART_PRESSED : UI_PART_HOVERED) : resting;
        UiThemeColor color = state == UI_PART_DISABLED ? UI_DISABLED_COLOR :
                             state == UI_PART_PRESSED ? UI_PRESSED_COLOR :
                             state == UI_PART_NORMAL ? UI_SURFACE_COLOR : UI_HOVER_COLOR;
        const UiPartRule *rule = part_rule(node, UI_PART_ITEM, state, value);
        failure = rule ? paint_part(draw->graphics, row, rule, tint) :
                         fill(draw->graphics, row, color_multiply(tint, theme->colors[color]));
        double indent = 0;
        if (!failure && collection->tree) {
            const UiTreeLink *link = collection->tree->links + i;
            Rect marker = ui_tree_marker(row, link->depth);
            indent = marker.x - row.x + marker.width;
            uint32_t ink = color_multiply(tint, theme->colors[UI_TEXT_COLOR]);
            if (!preview && drawable(marker))
                failure = draw_tree_connector(draw, node, row, marker, link, state, value, tint,
                                              color_multiply(ink, UINT32_C(0xffffff50)));
            if (!failure && link->child != SIZE_MAX && drawable(marker)) {
                UiPartState expander = state;
                if (draw->interaction && item_hovered) {
                    expander = resting;
                    if (ui_tree_hit_marker(node, i, draw->interaction->pointer))
                        expander = captured && draw->interaction->pressed_item_marker ? UI_PART_PRESSED : UI_PART_HOVERED;
                }
                failure = draw_tree_expander(draw, node, marker, expander, link->expanded, tint, ink);
            }
        }
        if (!failure && content) {
            Rect row_clip = shared_clip ? item_clip : ui_intersection(ui_collection_item_area(node, position), item_clip);
            if (drawable(row_clip)) {
                if (!shared_clip) failure = set_draw_scissor(draw, &row_clip);
                if (!failure && preview) {
                    UiDraw children = *draw;
                    children.preview_collection = false;
                    failure = draw_node(&children, content, overrides, tint, row_clip, enabled && !item->disabled);
                } else if (!failure) {
                    failure = draw_node(draw, content, overrides, tint, row_clip, enabled && !item->disabled);
                }
                const char *restored = set_draw_scissor(draw, &visible);
                if (!failure) failure = restored;
            }
            continue;
        }
        const TextLayout *label = NULL;
        if (!failure) failure = preview ? ui_collection_preview_label(node, i, &label) : ui_collection_label(node, position, &label);
        if (!failure && label) {
            double spare = fmax(0, row.width - indent - label->width - 12);
            TextAlign align = collection->typography.align;
            double x = row.x + indent + 6 + (align == TEXT_ALIGN_CENTER ? spare * 0.5 : align == TEXT_ALIGN_RIGHT ? spare : 0);
            // Keep nearest-sampled glyphs off the half-pixel boundary between bitmap rows.
            double y = round(row.y + (row.height - label->height) * 0.5);
            failure = text_draw_layout_clipped(draw->graphics, label,
                (Vec2){x, y},
                color_multiply(tint, theme->colors[UI_TEXT_COLOR]), &item_clip);
        }
    }
    const char *restored = set_draw_scissor(draw, has_clip ? &prior : NULL);
    return failure ? failure : restored;
}

static const char *draw_canvas_view(const UiDraw *draw, const UiNode *node, Rect content, Rect clip, uint32_t tint)
{
    Rect destination;
    Vec2 scale;
    if (!ui_canvas_destination(node, &destination, &scale)) return NULL;
    const UiCanvasBinding *binding = node->node_overrides->canvas;
    bool transformed = binding->zoom != 1 || binding->pan.x != 0 || binding->pan.y != 0;
    SpriteDraw options = {.position = {destination.x, destination.y}, .scale = scale, .tint = tint};
    if (!transformed) return graphics_blit_canvas(draw->graphics, binding->canvas, &options);
    Rect clipped = ui_intersection(content, clip);
    if (!drawable(ui_intersection(destination, clipped))) return NULL;
    const char *failure = set_draw_scissor(draw, &clipped);
    if (!failure) failure = graphics_blit_canvas(draw->graphics, binding->canvas, &options);
    const char *restored = set_draw_scissor(draw, &clip);
    return failure ? failure : restored;
}

static const char *draw_split(const UiDraw *draw, const UiNode *node, Rect clip, UiPartState state, uint32_t tint,
                             uint32_t surface, uint32_t ink)
{
    Rect divider = ui_split_divider(node);
    if (!drawable(divider)) return NULL;
    if (state == UI_PART_HOVERED && draw->interaction && !pointer_in_draw_bounds(draw, divider, clip))
        state = resting_part_state(draw, node, state);
    const UiPartRule *divider_rule = part_rule(node, UI_PART_DIVIDER, state, UI_PART_NORMAL);
    const UiPartRule *handle_rule = part_rule(node, UI_PART_HANDLE, state, UI_PART_NORMAL);
    const char *failure = divider_rule ? paint_part(draw->graphics, divider, divider_rule, tint) :
                                         fill(draw->graphics, divider, surface);
    if (failure || (divider_rule && !handle_rule)) return failure;
    bool horizontal = ui_split_horizontal(node);
    double width = fmin(divider.width, horizontal ? 3 : 24);
    double height = fmin(divider.height, horizontal ? 24 : 3);
    Rect handle = {divider.x + (divider.width - width) * 0.5, divider.y + (divider.height - height) * 0.5,
                   width, height};
    uint32_t shade = state == UI_PART_DISABLED ? 0xffffff40u : state == UI_PART_NORMAL ? 0xffffff80u : UINT32_MAX;
    return handle_rule ? paint_part(draw->graphics, handle, handle_rule, tint) :
                         fill(draw->graphics, handle, color_multiply(ink, shade));
}

static const char *draw_control(const UiDraw *draw, UiNode *node, const UiTheme *theme, uint32_t tint,
                                UiPartState state, bool skinned, Rect clip)
{
    Rect box = node->bounds;
    uint32_t text = color_multiply(tint, theme->colors[UI_TEXT_COLOR]);
    uint32_t accent = color_multiply(tint, theme->colors[UI_ACCENT_COLOR]);
    const char *failure = NULL;
    if (node->kind == UI_MENUITEM) {
        uint32_t ink = state == UI_PART_DISABLED ? color_multiply(text, 0xffffff80u) : text;
        Rect label = ui_menu_caption(node);
        failure = text_draw_layout_clipped(draw->graphics, &node->glyphs, ui_text_origin(node), ink, &label);
        if (failure || !ui_submenu(node)) return failure;
        Rect arrow = ui_submenu_indicator(node);
        if (!drawable(arrow)) return NULL;
        UiPartState fallback = ui_overlay_open(ui_submenu(node)) ? UI_PART_SELECTED : UI_PART_NORMAL;
        const UiPartRule *rule = part_rule(node, UI_PART_SUBMENU, state == UI_PART_NORMAL ? fallback : state, fallback);
        if (rule) return paint_part(draw->graphics, arrow, rule, tint);
        return draw_triangle(draw->graphics, (Vec2){arrow.x + 1, arrow.y},
            (Vec2){arrow.x + arrow.width - 1, arrow.y + arrow.height * 0.5},
            (Vec2){arrow.x + 1, arrow.y + arrow.height}, true, 1, ink);
    }
    if (ui_titled_overlay(node->kind)) {
        Rect title = ui_overlay_title(node);
        Rect close = ui_overlay_close(node);
        UiPartState title_state = chrome_state(draw, node, UI_PART_TITLE_BAR, state);
        failure = part_box(draw, node, title, UI_PART_TITLE_BAR, title_state, tint,
                           color_multiply(tint, theme->colors[UI_SURFACE_COLOR]));
        if (!failure && drawable(title)) {
            Rect label = {title.x + 3, title.y, fmax(0, close.x - title.x - 7), title.height};
            failure = text_draw_layout_clipped(draw->graphics, &node->glyphs,
                (Vec2){label.x, label.y + (label.height - node->glyphs.height) * 0.5}, text, &label);
        }
        if (!failure && drawable(close)) {
            UiPartState close_state = chrome_state(draw, node, UI_PART_CLOSE, UI_PART_NORMAL);
            const UiPartRule *rule = part_rule(node, UI_PART_CLOSE, close_state, UI_PART_NORMAL);
            if (rule) return paint_part(draw->graphics, close, rule, tint);
            double x = close.x + close.width * 0.5, y = close.y + close.height * 0.5;
            double arm = fmin(close.width, close.height) * 0.22;
            failure = draw_line(draw->graphics, (Vec2){x - arm, y - arm}, (Vec2){x + arm, y + arm}, 1, text);
            if (!failure) failure = draw_line(draw->graphics, (Vec2){x + arm, y - arm}, (Vec2){x - arm, y + arm}, 1, text);
        }
        return failure;
    }
    if (node->kind == UI_COLORPICKER) {
        return draw_picker(draw, node, box, clip, theme, tint, state);
    }
    if (node->kind == UI_COLORPICKERBUTTON) {
        failure = draw_swatch(draw, node, (Rect){box.x + 6, box.y + 4, fmin(22, box.width - 12), box.height - 8}, state, tint);
    } else if (node->kind == UI_CHECKBOX) {
        Rect mark = {box.x + 7, box.y + (box.height - 12) * 0.5, 12, 12};
        bool checked = ui_checked(node);
        UiPartState value = checked ? UI_PART_CHECKED : UI_PART_UNCHECKED;
        const UiPartRule *indicator = part_rule(node, UI_PART_INDICATOR, state == UI_PART_NORMAL ? value : state, value);
        failure = indicator ? paint_part(draw->graphics, mark, indicator, tint) :
                              draw_rect(draw->graphics, mark, checked, 1, accent);
    } else if (node->kind == UI_TOGGLESWITCH) {
        bool checked = ui_checked(node);
        UiPartState value = checked ? UI_PART_CHECKED : UI_PART_UNCHECKED;
        UiPartState active = state == UI_PART_NORMAL ? value : state;
        double width = fmin(34, fmax(0, box.width - 10)), height = fmin(14, box.height);
        Rect track = {box.x + 5, box.y + (box.height - height) * 0.5, width, height};
        Rect thumb = {track.x + (checked ? fmax(0, width - height) : 0), track.y, fmin(height, width), height};
        const UiPartRule *track_rule = part_rule(node, UI_PART_TRACK, active, value);
        const UiPartRule *thumb_rule = part_rule(node, UI_PART_THUMB, active, value);
        failure = track_rule ? paint_part(draw->graphics, track, track_rule, tint) :
                              fill(draw->graphics, track, checked ? accent : color_multiply(tint, theme->colors[UI_PRESSED_COLOR]));
        if (!failure) {
            failure = thumb_rule ? paint_part(draw->graphics, thumb, thumb_rule, tint) : fill(draw->graphics, thumb, text);
        }
    } else if (ui_range_kind(node->kind) && node->kind != UI_SPINBOX) {
        failure = draw_range(draw, node, theme, tint, state, skinned, clip);
    } else if (ui_separator_kind(node->kind)) {
        Rect line = ui_content_bounds(node);
        const UiPartRule *divider = part_rule(node, UI_PART_DIVIDER, state, UI_PART_NORMAL);
        bool horizontal = ui_range_style(node).axis == UI_AXIS_HORIZONTAL;
        double thickness = ui_part_line_thickness(divider, horizontal);
        if (horizontal) {
            line.y += fmax(0, line.height - thickness) * 0.5;
            line.height = fmin(thickness, line.height);
        } else {
            line.x += fmax(0, line.width - thickness) * 0.5;
            line.width = fmin(thickness, line.width);
        }
        failure = divider ? paint_part(draw->graphics, line, divider, tint) : fill(draw->graphics, line, accent);
    } else if (ui_split_kind(node->kind)) {
        failure = draw_split(draw, node, clip, state, tint, color_multiply(tint, theme->colors[UI_SURFACE_COLOR]), text);
    } else if (node->kind == UI_CANVASVIEW) {
        Rect content = ui_content_bounds(node);
        failure = part_box(draw, node, content, UI_PART_CANVAS, state, tint, 0);
        if (!failure) failure = draw_canvas_view(draw, node, content, clip, tint);
    } else if (node->kind == UI_OPTIONBUTTON || node->kind == UI_MENUBUTTON) {
        double mid = box.y + box.height * 0.5;
        double right = box.x + box.width;
        const UiPartRule *arrow = part_rule(node, UI_PART_ARROW, state, UI_PART_NORMAL);
        failure = arrow ? paint_part(draw->graphics, (Rect){right - 16, mid - 2, 8, 5}, arrow, tint) :
                          draw_triangle(draw->graphics, (Vec2){right - 16, mid - 2}, (Vec2){right - 8, mid - 2},
                                (Vec2){right - 12, mid + 3}, true, 1, accent);
    }
    if (!failure && ui_is_text_control(node)) {
        Vec2 origin = ui_text_origin(node);
        bool editing = state != UI_PART_DISABLED && ui_editable(node) && object_handle_equal(draw->focused, node->handle);
        const UiPartRule *caret = NULL;
        Rect caret_box = {0};
        if (editing) {
            caret = part_rule(node, UI_PART_CARET, UI_PART_FOCUSED, UI_PART_NORMAL);
            double width = ui_part_line_thickness(caret, false);
            double height = fmax(ui_display_glyphs(node)->size, 1);
            Vec2 cursor = ui_reveal_editing_caret(node, ui_content_bounds(node), &origin, width);
            caret_box = (Rect){cursor.x, cursor.y - height, width, height};
            failure = draw_selection(draw, node, origin, tint, accent);
        }
        if (!failure && node->kind == UI_LABEL && (node->style.shadow_color & UINT32_C(0xff))) {
            Vec2 shadow = {origin.x + node->style.shadow_offset.x, origin.y + node->style.shadow_offset.y};
            failure = text_draw_styled(draw->graphics, &node->glyphs, shadow, node->style.shadow_color,
                                       NULL, 0, tint, UINT64_MAX, 0, false);
        }
        if (!failure) {
            failure = node->text_color_count ?
                text_draw_styled(draw->graphics, &node->glyphs, origin, theme->colors[UI_TEXT_COLOR],
                                 node->text_colors, node->text_color_count, tint, UINT64_MAX, 0, false) :
                text_draw_layout(draw->graphics, ui_display_glyphs(node), origin, text);
        }
        if (!failure && editing) {
            failure = draw_edit_marker(draw, node, origin, caret_box, caret, tint, accent);
        }
    }
    return failure;
}

static const char *draw_spin_buttons(const UiDraw *draw, const UiNode *node, const UiTheme *theme,
                                    uint32_t tint, UiPartState state, Rect clip)
{
    const char *failure = NULL;
    bool pointer = range_pointer_over(draw, node, clip);
    UiPart captured = range_pointer_capture(draw, node);
    UiPartState resting = resting_part_state(draw, node, state);
    for (unsigned i = 0; i < 2 && !failure; ++i) {
        bool increment = i == 0;
        Rect box = ui_spin_button(node, increment);
        UiPart part = increment ? UI_PART_INCREMENT : UI_PART_DECREMENT;
        UiPart hovered = pointer && (draw->interaction->pointer_present || part == captured) &&
                         ui_contains_point(box, draw->interaction->pointer) ? part : UI_PART_COUNT;
        UiPartState arrow_state = range_part_state(part, hovered, captured, resting);
        const UiPartRule *rule = part_rule(node, part, arrow_state, UI_PART_NORMAL);
        if (rule) {
            failure = paint_part(draw->graphics, box, rule, tint);
        } else if (drawable(box)) {
            double x = box.x + box.width * 0.5, y = box.y + box.height * 0.5;
            double w = fmin(4, box.width * 0.5), h = fmin(2, box.height * 0.5) * (increment ? 1 : -1);
            failure = draw_triangle(draw->graphics, (Vec2){x - w, y + h}, (Vec2){x + w, y + h},
                                    (Vec2){x, y - h}, true, 1, color_multiply(tint, theme->colors[UI_ACCENT_COLOR]));
        }
    }
    return failure;
}

static const char *draw_headers(const UiDraw *draw, const UiNode *node, const UiTheme *theme,
                                Rect clip, uint32_t tint, bool enabled)
{
    const UiPageLayout *pages = ui_pages(node);
    bool fold = node->kind == UI_FOLDPANEL;
    bool hovered = object_handle_equal(node->handle, draw->hovered);
    bool pressed = object_handle_equal(node->handle, draw->pressed);
    bool focused = object_handle_equal(node->handle, draw->focused);
    uint32_t text = color_multiply(tint, theme->colors[UI_TEXT_COLOR]);
    const char *failure = NULL;
    double offset = 0;
    for (size_t i = 0; i < pages->count && !failure; ++i) {
        const UiHeader *header = pages->headers + i;
        const UiNode *tab = fold ? NULL : node->children[header->child_index];
        Rect box = ui_header_bounds(node, i, offset);
        offset += header->width;
        Rect header_clip = ui_intersection(box, clip);
        if (!drawable(header_clip)) continue;
        bool active = fold ? pages->expanded : tab == pages->active;
        bool header_hovered = hovered && (draw->interaction ? ui_contains_point(header_clip, draw->interaction->pointer) :
                                                              pages->hovered == i);
        bool captured = header_hovered && pressed && (fold || (draw->interaction &&
            object_handle_equal(tab->handle, draw->interaction->pressed_tab)));
        UiPartState state = !enabled || (tab && !tab->style.enabled) ? UI_PART_DISABLED :
            captured ? UI_PART_PRESSED : header_hovered ? UI_PART_HOVERED :
            focused && (fold || active) ? UI_PART_FOCUSED :
            active && !fold ? UI_PART_SELECTED : UI_PART_NORMAL;
        UiPartState fallback = fold ? active ? UI_PART_CHECKED : UI_PART_UNCHECKED :
                                    active ? UI_PART_SELECTED : UI_PART_NORMAL;
        UiPart part = fold ? UI_PART_FOLD_HEADER : UI_PART_TAB;
        const UiPartRule *rule = part_rule(node, part, state == UI_PART_NORMAL ? fallback : state, fallback);
        UiThemeColor color = state == UI_PART_DISABLED ? UI_DISABLED_COLOR :
            state == UI_PART_PRESSED ? UI_PRESSED_COLOR :
            state == UI_PART_HOVERED || (active && !fold) ? UI_HOVER_COLOR : UI_SURFACE_COLOR;
        failure = rule ? paint_part(draw->graphics, box, rule, tint) :
                         fill(draw->graphics, box, color_multiply(tint, theme->colors[color]));
        if (!failure && fold) {
            double x = box.x + 12, y = box.y + box.height * 0.5;
            const UiPartRule *marker = part_rule(node, UI_PART_INDICATOR, state == UI_PART_NORMAL ? fallback : state, fallback);
            if (marker) {
                failure = paint_part(draw->graphics, (Rect){x - 4, y - 4, 8, 8}, marker, tint);
            } else {
                Vec2 a = {x - 3, y - 3};
                Vec2 b = active ? (Vec2){x + 3, y - 3} : (Vec2){x - 3, y + 3};
                Vec2 c = active ? (Vec2){x, y + 3} : (Vec2){x + 3, y};
                failure = draw_triangle(draw->graphics, a, b, c, true, 1, text);
            }
        }
        if (!failure && header->caption.count) {
            double x = box.x + (fold ? 22 : fmax(4, (box.width - header->caption.width) * 0.5));
            Vec2 at = {x, box.y + (box.height - header->caption.height) * 0.5};
            bool clip_text = x + header->caption.width > box.x + box.width || header->caption.height > box.height;
            if (clip_text) failure = set_draw_scissor(draw, &header_clip);
            if (!failure) failure = text_draw_layout(draw->graphics, &header->caption, at, text);
            if (clip_text) {
                const char *restored = set_draw_scissor(draw, &clip);
                if (!failure) failure = restored;
            }
        }
    }
    return failure;
}

static const char *draw_drop_indicator(const UiDraw *draw, const UiNode *node, const UiDrag *drag, uint32_t tint, Rect clip)
{
    UiPartState state = drag->accepted ? UI_PART_DRAG_ACCEPTED : UI_PART_DRAG_REJECTED;
    const UiPartRule *rule = part_rule(node, UI_PART_DROP_INDICATOR, state, UI_PART_NORMAL);
    Rect bounds = node->bounds;
    bool insertion = drag->has_location && drag->location.placement != UI_TREE_INSIDE;
    if (drag->has_location && ui_has_items(node)) {
        bool horizontal = node->kind != UI_GRIDVIEW;
        double thickness = insertion && rule && rule->image ? ui_part_line_thickness(rule, horizontal) : 3;
        bounds = ui_collection_drop_marker(node, drag->location, thickness);
        clip = ui_intersection(clip, ui_content_bounds(node));
    }
    Rect visible = ui_intersection(bounds, clip);
    if (!drawable(visible)) return NULL;

    // Keep atlas sampling and outlines anchored to the original rectangle.
    bool cropped = visible.width < bounds.width || visible.height < bounds.height;
    Rect previous;
    bool had_scissor = cropped && draw_scissor(draw, &previous);
    const char *failure = cropped ? set_draw_scissor(draw, &visible) : NULL;
    if (!failure) {
        uint32_t color = color_multiply(tint, drag->accepted ? 0x46c08affu : 0xdb6464ffu);
        if (rule) failure = paint_part(draw->graphics, bounds, rule, tint);
        else if (insertion) failure = fill(draw->graphics, bounds, color);
        else failure = draw_rect(draw->graphics, bounds, false, 2, color);
    }
    if (cropped) {
        const char *restored = set_draw_scissor(draw, had_scissor ? &previous : NULL);
        if (!failure) failure = restored;
    }
    return failure;
}

static const char *draw_node(const UiDraw *draw, UiNode *node, UiTheme overrides, uint32_t tint, Rect clip, bool enabled)
{
    if (!node->style.visible || !drawable(clip)) {
        return NULL;
    }
    bool own_visible = drawable(ui_intersection(node->bounds, clip));
    if (!own_visible && !node->child_count) return NULL;
    if (node->tint != UINT32_MAX) tint = color_multiply(tint, node->tint);
    enabled &= node->style.enabled;
    if (node->theme.defined) ui_merge_colors(&overrides, &node->theme, node->theme.defined);
    const UiTheme *theme = &default_theme;
    UiTheme resolved;
    if (node->themed_colors.defined || overrides.defined) {
        resolved = default_theme;
        ui_merge_colors(&resolved, &node->themed_colors, node->themed_colors.defined);
        ui_merge_colors(&resolved, &overrides, overrides.defined);
        theme = &resolved;
    }
    UiSkinState state = enabled && node == draw->focused_overlay ? UI_FOCUSED : skin_state(draw, node, clip, enabled);
    const UiSkin *skin = ui_effective_skin(node);
    Image *image = NULL;
    if (skin) {
        image = skin->images[state] ? skin->images[state] : skin->images[UI_NORMAL];
    }
    const UiPartRule *background = NULL;
    if (own_visible && (node->has_themed_parts || node->node_overrides)) {
        UiPartState fallback = UI_PART_NORMAL;
        if (ui_toggleable(node)) fallback = ui_checked(node) ? UI_PART_CHECKED : UI_PART_UNCHECKED;
        if (node->kind == UI_MENUITEM && ui_overlay_open(ui_submenu(node))) fallback = UI_PART_SELECTED;
        UiPart part = ui_overlay_kind(node->kind) ? UI_PART_POPUP : node->kind == UI_MENUITEM ? UI_PART_ITEM : UI_PART_BACKGROUND;
        background = part_rule(node, part, state == UI_NORMAL ? fallback : (UiPartState)state, fallback);
        if (!background && part != UI_PART_BACKGROUND)
            background = part_rule(node, UI_PART_BACKGROUND, state == UI_NORMAL ? fallback : (UiPartState)state, fallback);
    }
    const char *failure = NULL;
    Rect content_clip = node->style.clip ? ui_intersection(ui_content_bounds(node), clip) : clip;
    size_t children = ui_paint_child_count(node);
    size_t first_front = 0;
    if (own_visible && children && drawable(content_clip) && ui_paints_over_negative_children(node)) {
        if (!ui_paint_order(node)) return "out of memory ordering UI layers";
        if (node->paint[0].node->style.layer < 0) {
            if (node->style.clip) failure = set_draw_scissor(draw, &content_clip);
            for (; first_front < children && !failure; ++first_front) {
                UiNode *child = node->paint[first_front].node;
                if (child->style.layer >= 0) break;
                if (ui_in_flow(child)) failure = draw_node(draw, child, overrides, tint, content_clip, enabled);
            }
            if (node->style.clip) {
                const char *restored = set_draw_scissor(draw, &clip);
                if (!failure) failure = restored;
            }
        }
    }
    if (!failure && own_visible) {
        if (!background && !image && !node->has_background && !(theme->defined & (1u << UI_BACKGROUND_COLOR)) &&
            ui_overlay_kind(node->kind)) {
            failure = fill(draw->graphics, node->bounds, color_multiply(tint, theme->colors[UI_SURFACE_COLOR]));
        } else {
            failure = draw_background(draw, node, theme, tint, state, image, skin, background);
        }
    }
    if (!failure && own_visible && node->kind == UI_ANIMATEDIMAGE) {
        Animator *player = ui_animator(node);
        Image *frame = player ? animation_image(player) : NULL;
        if (frame) {
            UiImageMode mode = node->node_overrides->image_mode;
            failure = draw_image_mode(draw->graphics, image_display(node, mode), frame, mode, tint);
        }
    }
    if (!failure && own_visible && node->kind == UI_SPINBOX) {
        failure = draw_spin_buttons(draw, node, theme, tint, (UiPartState)state, clip);
    }
    if (!failure && node->style.clip) {
        failure = set_draw_scissor(draw, &content_clip);
    }
    bool items = node->node_overrides && ui_has_items(node);
    if (!failure && own_visible && drawable(content_clip)) {
        if (ui_has_header(node->kind)) {
            failure = draw_headers(draw, node, theme, content_clip, tint, enabled);
            Rect body = ui_page_body(node);
            if (!failure && drawable(body)) {
                failure = part_box(draw, node, body, UI_PART_PAGE, (UiPartState)state, tint, 0);
            }
            if (!failure && node->style.clip) {
                content_clip = ui_intersection(body, content_clip);
                failure = set_draw_scissor(draw, &content_clip);
            }
        } else if (items) {
            failure = draw_collection(draw, node, theme, overrides, content_clip, tint, enabled);
        } else if (ui_control_has(node->kind, UI_CONTROL_TEXT) || ui_control_specs[node->kind].parts) {
            failure = draw_control(draw, node, theme, tint, (UiPartState)state, image && !background, content_clip);
        }
    }
    bool titled = ui_titled_overlay(node->kind);
    if (!failure && titled && node->style.clip) {
        content_clip = ui_intersection(content_clip, ui_overlay_body(node));
        failure = set_draw_scissor(draw, &content_clip);
    }
    if (!failure && first_front < children && drawable(content_clip)) {
        if (node->kind == UI_TABPANEL) {
            UiNode *active = ui_pages(node)->active;
            if (active) failure = draw_node(draw, active, overrides, tint, content_clip, enabled);
        } else if (node->kind != UI_FOLDPANEL || ui_expanded(node)) {
            if (!ui_paint_order(node)) {
                failure = "out of memory ordering UI layers";
            }
            for (size_t i = first_front; i < children && !failure; ++i) {
                UiNode *child = node->paint[i].node;
                if (ui_in_flow(child)) failure = draw_node(draw, child, overrides, tint, content_clip, enabled);
            }
        }
    }
    if (node->style.clip) {
        const char *restored = set_draw_scissor(draw, &clip);
        failure = failure ? failure : restored;
    }
    const UiPartRule *frame = NULL;
    if (!failure && own_visible && titled) {
        frame = part_rule(node, UI_PART_FRAME, (UiPartState)state, UI_PART_NORMAL);
        if (frame) failure = draw_window_frame(draw, node->bounds, frame, tint);
    }
    if (!failure && own_visible && node->kind == UI_WINDOW)
        failure = draw_window_grip(draw, node, tint, color_multiply(tint, theme->colors[UI_TEXT_COLOR]));
    bool directly_focused = object_handle_equal(node->handle, draw->focused);
    if (!failure && own_visible && enabled && (directly_focused || node == draw->focused_overlay)) {
        const UiPartRule *focus = part_rule(node, UI_PART_FOCUS, UI_PART_FOCUSED, UI_PART_NORMAL);
        if (focus) failure = paint_part(draw->graphics, node->bounds, focus, tint);
        else if (directly_focused && !frame)
            failure = draw_rect(draw->graphics, node->bounds, false, 1,
                                color_multiply(tint, theme->colors[UI_FOCUS_COLOR]));
    }
    if (!failure && own_visible && enabled && draw->interaction && draw->interaction->drag.active &&
        object_handle_equal(draw->interaction->drag.target, node->handle)) {
        failure = draw_drop_indicator(draw, node, &draw->interaction->drag, tint, clip);
    }
    return failure;
}

static UiTheme overlay_inheritance(const UiNode *node, uint32_t *color)
{
    UiTheme theme = {0};
    const UiNode *ancestors[UI_DEPTH_LIMIT];
    size_t depth = 0;
    for (const UiNode *item = node; item && depth < UI_DEPTH_LIMIT; item = item->parent)
        ancestors[depth++] = item;
    uint32_t tint = UINT32_MAX;
    while (depth) {
        const UiNode *item = ancestors[--depth];
        ui_merge_colors(&theme, &item->theme, item->theme.defined);
        tint = color_multiply(tint, item->tint);
    }
    *color = tint;
    return theme;
}

static const char *draw_popup(const UiDraw *draw, UiNode *node, UiChoicePopup choices, unsigned color_capture,
                              Rect viewport, Rect clip)
{
    bool picker = node->kind == UI_COLORPICKERBUTTON;
    UiChoiceGeometry geometry = picker ? (UiChoiceGeometry){0} : ui_choice_geometry(node, viewport);
    Rect bounds = picker ? ui_picker_popup_bounds(node, viewport) : geometry.bounds;
    Rect visible = ui_intersection(bounds, clip);
    if (!drawable(visible)) return NULL;
    uint32_t tint;
    UiTheme inherited = overlay_inheritance(node, &tint), theme = default_theme;
    ui_merge_colors(&theme, &node->themed_colors, node->themed_colors.defined);
    ui_merge_colors(&theme, &inherited, inherited.defined);
    bool captured = picker ? color_capture != 0 : choices.pressed != SIZE_MAX;
    bool point_in_popup = !draw->interaction->pointer_outside && ui_contains_point(visible, draw->interaction->pointer);
    bool hovered = draw->interaction->pointer_present && point_in_popup;
    bool focused = object_handle_equal(draw->focused, node->handle);
    UiPartState surface = captured ? UI_PART_PRESSED : hovered ? UI_PART_HOVERED :
                          focused ? UI_PART_FOCUSED : UI_PART_NORMAL;
    const char *failure = set_draw_scissor(draw, &visible);
    if (!failure) failure = part_box(draw, node, bounds, UI_PART_POPUP, surface, tint,
                                     color_multiply(tint, theme.colors[UI_SURFACE_COLOR]));
    if (picker) {
        UiPartState state = color_capture ? UI_PART_PRESSED : UI_PART_FOCUSED;
        return failure ? failure : draw_picker(draw, node, bounds, visible, &theme, tint, state);
    }
    size_t first = choices.first;
    if (first > node->choice_count - geometry.count) first = node->choice_count - geometry.count;
    // The popup can move or show a different visible range after input routing.
    size_t hovered_row = point_in_popup && (hovered || captured) ?
                         ui_choice_row(&geometry, draw->interaction->pointer) : SIZE_MAX;
    for (size_t i = 0; i < geometry.count && !failure; ++i) {
        size_t index = first + i;
        Rect row = {bounds.x, bounds.y + (double)i * geometry.row_height, bounds.width, geometry.row_height};
        UiPartState selected = node->kind == UI_OPTIONBUTTON && index == (size_t)ui_selected(node) ?
                               UI_PART_SELECTED : UI_PART_NORMAL;
        UiPartState state = i == hovered_row && index == choices.pressed ? UI_PART_PRESSED :
                            i == hovered_row ? UI_PART_HOVERED :
                            index == choices.active ? UI_PART_FOCUSED : selected;
        UiThemeColor color = state == UI_PART_PRESSED ? UI_PRESSED_COLOR : UI_HOVER_COLOR;
        const UiPartRule *rule = part_rule(node, UI_PART_ITEM, state, selected);
        if (rule) {
            failure = paint_part(draw->graphics, row, rule, tint);
        } else if (state != UI_PART_NORMAL) {
            failure = fill(draw->graphics, row, color_multiply(tint, theme.colors[color]));
        }
        Rect row_clip = ui_intersection(row, visible);
        if (!failure && drawable(row_clip)) {
            const TextLayout *label;
            failure = ui_choice_label(node, index, &label);
            if (!failure && label && label->count) {
                double spare = fmax(0, row.width - 16 - label->width);
                TextAlign align = node->node_overrides->choice_style.align;
                double x = row.x + 8 + (align == TEXT_ALIGN_RIGHT ? spare : align == TEXT_ALIGN_CENTER ? spare * 0.5 : 0);
                failure = set_draw_scissor(draw, &row_clip);
                if (!failure) failure = text_draw_layout(draw->graphics, label,
                    (Vec2){x, row.y + (row.height - label->height) * 0.5},
                    color_multiply(tint, theme.colors[UI_TEXT_COLOR]));
                const char *restored = set_draw_scissor(draw, &visible);
                if (!failure) failure = restored;
            }
        }
    }
    return failure;
}

static const char *draw_retained_overlay(const UiDraw *draw, UiNode *node, Rect clip)
{
    uint32_t tint;
    UiTheme overrides = overlay_inheritance(node->parent, &tint);
    const char *failure = set_draw_scissor(draw, &clip);
    if (!failure && ui_overlay_modal(node))
        failure = part_box(draw, node, clip, UI_PART_BACKDROP, UI_PART_NORMAL,
                           color_multiply(tint, node->tint), 0x00000068u);
    return failure ? failure : draw_node(draw, node, overrides, tint, clip, true);
}

static const char *draw_drag_preview(Graphics *graphics, const UiInteraction *interaction, Rect viewport, Rect clip,
                                     UiResolve resolve, void *context)
{
    const UiDrag *drag = &interaction->drag;
    if (!drag->active || drag->hide_preview) return NULL;
    UiNode *source = resolve(context, drag->source);
    if (!ui_drag_source_available(interaction, source, resolve, context)) return NULL;
    bool custom = drag->preview.kind == VALUE_UI_NODE;
    UiNode *preview = custom ? resolve(context, drag->preview.as.object.handle) : source;
    if (!preview) return NULL;
    bool collection = !custom && drag->has_item && ui_has_items(source);
    Rect bounds = preview->bounds;
    if (collection) {
        size_t index = ui_collection_item_index(source, drag->item);
        size_t row = ui_collection_row(source->node_overrides->collection, index);
        bounds = ui_collection_rect(source, row == SIZE_MAX ? 0 : row);
    }
    Vec2 offset = custom || collection || !drag->from_pointer ?
        (Vec2){drag->position.x + 12 - bounds.x, drag->position.y + 14 - bounds.y} :
        (Vec2){drag->position.x - drag->origin.x, drag->position.y - drag->origin.y};
    Camera camera;
    camera_init(&camera);
    camera.position = (Vec2){viewport.width * 0.5, viewport.height * 0.5};
    camera.offset = offset;
    const char *failure = graphics_set_camera(graphics, &camera);
    clip.x -= offset.x;
    clip.y -= offset.y;
    uint32_t tint;
    UiTheme theme = overlay_inheritance(preview->parent, &tint);
    UiDraw draw = {.graphics = graphics, .offset = offset, .preview_collection = collection, .preview_item = drag->item};
    if (!failure) failure = set_draw_scissor(&draw, &clip);
    tint = color_multiply(tint, 0xffffffbfu);
    if (!failure && collection) {
        ui_merge_colors(&theme, &source->theme, source->theme.defined);
        UiTheme resolved = default_theme;
        ui_merge_colors(&resolved, &source->themed_colors, source->themed_colors.defined);
        ui_merge_colors(&resolved, &theme, theme.defined);
        failure = draw_collection(&draw, source, &resolved, theme, clip, color_multiply(tint, source->tint), true);
    } else if (!failure) {
        failure = draw_node(&draw, preview, theme, tint, clip, true);
    }
    const char *restore = graphics_set_camera(graphics, NULL);
    return failure ? failure : restore;
}

static const char *draw_ui_frame(UiNode *root, Graphics *graphics, ObjectHandle focused, ObjectHandle hovered,
                                 ObjectHandle pressed, const UiInteraction *interaction, UiResolve resolve, void *context)
{
    Vec2 size;
    if (!graphics_target_size(graphics, &size)) {
        return "UI drawing requires a window or canvas target";
    }
    Rect previous;
    bool clipped = graphics_scissor(graphics, &previous);
    Rect viewport = {0, 0, size.x, size.y};
    Rect clip = clipped ? ui_intersection(previous, viewport) : viewport;
    UiDraw draw = {.graphics = graphics, .focused = focused, .hovered = hovered, .pressed = pressed, .interaction = interaction};
    if (interaction && focused.generation) {
        // Layout and ownership can change between input dispatch and drawing.
        const UiNode *layer = resolve(context, focused);
        if (!ui_focusable(layer) ||
            (interaction->overlay_count && !ui_focus_allowed(interaction, layer, resolve, context))) {
            draw.focused = (ObjectHandle){0};
        } else if (interaction->overlay_count) {
            while (layer && !ui_overlay_kind(layer->kind)) layer = layer->parent;
            draw.focused_overlay = layer;
        }
    }
    if (interaction && interaction->overlay_count && interaction->overlay_pointer.generation) {
        // Applying a drag sample can move the title or grip after input routes the pointer.
        draw.chrome_hover = resolve(context, interaction->overlay_pointer);
        draw.chrome_hover_part = ui_overlay_chrome_part(draw.chrome_hover, interaction->pointer);
    }
    const char *failure = ui_in_flow(root) ? draw_node(&draw, root, (UiTheme){0}, UINT32_MAX, clip, true) : NULL;
    if (interaction && object_handle_equal(root->handle, interaction->root)) {
        for (size_t i = 0; i < interaction->overlay_count && !failure; ++i) {
            const UiOverlayEntry *entry = &interaction->overlays[i];
            UiNode *layer = resolve(context, entry->node);
            if (!ui_overlay_entry_visible(interaction, entry, layer, root, resolve, context)) continue;
            failure = entry->transient ? draw_popup(&draw, layer, interaction->choices, interaction->color_capture,
                                                     graphics_ui_visible_area(graphics, viewport), clip) :
                                         draw_retained_overlay(&draw, layer, clip);
        }
    }
    UiNode *tip = interaction ? ui_shown_tooltip(interaction, root, resolve, context) : NULL;
    if (!failure && tip) failure = draw_retained_overlay(&draw, tip, clip);
    if (!failure && interaction && object_handle_equal(interaction->drag.root, root->handle)) {
        failure = draw_drag_preview(graphics, interaction, viewport, clip, resolve, context);
    }
    const char *restored = graphics_set_scissor(graphics, clipped ? &previous : NULL);
    return failure ? failure : restored;
}

const char *ui_draw_interaction(UiNode *root, Graphics *graphics, const UiInteraction *interaction,
                                UiResolve resolve, void *context)
{
    return draw_ui_frame(root, graphics, interaction->focused, interaction->hovered, interaction->pressed,
                         interaction, resolve, context);
}

const char *ui_draw(UiNode *root, Graphics *graphics, ObjectHandle focused, ObjectHandle hovered, ObjectHandle pressed)
{
    return draw_ui_frame(root, graphics, focused, hovered, pressed, NULL, NULL, NULL);
}
