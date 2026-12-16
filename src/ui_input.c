#include "ui_input.h"
#include "ui_internal.h"
#include "string_value.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

bool ui_editable(const UiNode *node)
{
    return node && ui_event_supported(node->kind, UI_EVENT_SUBMITTED);
}

bool ui_pressable(const UiNode *node)
{
    return node && ui_event_supported(node->kind, UI_EVENT_PRESSED);
}

bool ui_focusable(const UiNode *node)
{
    if (!node || !ui_can_focus(node)) {
        return false;
    }
    for (const UiNode *item = node; item; item = item->parent) {
        if (!ui_participates(item) || !item->style.enabled) {
            return false;
        }
    }
    return true;
}

bool ui_inside_tree(const UiNode *node, const UiNode *root)
{
    for (const UiNode *item = node; item; item = item->parent) {
        if (item == root) {
            return true;
        }
    }
    return false;
}

const UiNode *ui_root(const UiNode *node)
{
    if (node) {
        while (node->parent) {
            node = node->parent;
        }
    }
    return node;
}

static bool continuation(char byte)
{
    return ((unsigned char)byte & 0xc0u) == 0x80u;
}

static size_t next_character(Text text, size_t offset)
{
    if (offset < text.length) {
        do {
            ++offset;
        } while (offset < text.length && continuation(text.data[offset]));
    }
    return offset;
}

static size_t last_character(Text text, size_t offset)
{
    if (offset) {
        do {
            --offset;
        } while (offset && continuation(text.data[offset]));
    }
    return offset;
}

static size_t line_start(Text text, size_t offset)
{
    while (offset && text.data[offset - 1] != '\n') {
        --offset;
    }
    return offset;
}

static size_t line_end(Text text, size_t offset)
{
    while (offset < text.length && text.data[offset] != '\n') {
        ++offset;
    }
    return offset;
}

static size_t caret_line(Text text, size_t offset, bool down)
{
    size_t old = line_start(text, offset);
    size_t other;
    if (down) {
        other = line_end(text, offset);
        if (other == text.length) {
            return offset;
        }
        ++other;
    } else {
        if (!old) {
            return offset;
        }
        other = line_start(text, old - 1);
    }
    size_t end = line_end(text, other);
    while (old < offset && other < end) {
        old = next_character(text, old);
        other = next_character(text, other);
    }
    return other;
}

static void selection_range(const UiNode *node, size_t *first, size_t *last)
{
    *first = node->caret < node->selection ? node->caret : node->selection;
    *last = node->caret > node->selection ? node->caret : node->selection;
}

Text ui_selection(const UiNode *node)
{
    if (!ui_editable(node)) {
        return (Text){0};
    }
    size_t first, last;
    selection_range(node, &first, &last);
    return last > first ? (Text){node->text.data + first, last - first} : (Text){0};
}

double ui_caret_x(const UiNode *node, size_t offset, double *baseline)
{
    uint32_t character = 0;
    for (size_t i = 0; i < offset; ++i) {
        character += !continuation(node->text.data[i]);
    }
    const TextGlyph *best = NULL;
    *baseline = node->glyphs.ascent > 0 ? node->glyphs.ascent : node->glyphs.size;
    for (size_t i = 0; i < node->glyphs.count; ++i) {
        const TextGlyph *glyph = node->glyphs.glyphs + i;
        if (glyph->cluster == character) {
            *baseline = glyph->y;
            return glyph->x;
        }
        if (glyph->through <= character && (!best || glyph->through >= best->through)) {
            best = glyph;
        }
    }
    uint32_t before = best ? best->through : 0;
    double lines = 0;
    while (character > before && offset) {
        offset = last_character(node->text, offset);
        lines += node->text.data[offset] == '\n';
        --character;
    }
    *baseline = (best ? best->y : *baseline) + lines * node->glyphs.line_height;
    return best && lines == 0 ? best->x + best->advance : 0;
}

Rect ui_editing_area(UiNode *node, double *caret)
{
    Rect content = ui_content_bounds(node);
    Vec2 origin = ui_text_origin(node);
    double baseline;
    double x = origin.x + ui_caret_x(node, node->caret, &baseline);
    double y = origin.y + baseline;
    double height = fmin(content.height, node->glyphs.size);
    double right = content.x + fmax(0, content.width - 1);
    double bottom = content.y + fmax(0, content.height - 2);
    Vec2 previous = node->text_scroll;
    node->text_scroll.x = fmax(0, node->text_scroll.x + x - fmax(content.x, fmin(right, x)));
    node->text_scroll.y = fmax(0, node->text_scroll.y + y - fmax(content.y + height, fmin(bottom, y)));
    *caret = fmax(0, fmin(content.width, x - content.x - (node->text_scroll.x - previous.x)));
    y -= node->glyphs.size + node->text_scroll.y - previous.y;
    y = fmax(content.y, fmin(content.y + content.height - height, y));
    return (Rect){content.x, y, content.width, height};
}

static size_t pick_caret(const UiNode *node, double x, double y)
{
    uint32_t nearest = 0;
    double minimum = INFINITY;
    for (size_t i = 0; i < node->glyphs.count; ++i) {
        const TextGlyph *glyph = node->glyphs.glyphs + i;
        double left = fabs(x - glyph->x), right = fabs(x - glyph->x - glyph->advance);
        double distance = fmin(left, right) + 2 * fabs(y - glyph->y + node->glyphs.size * 0.35);
        if (distance < minimum) {
            nearest = left <= right ? glyph->cluster : glyph->through;
            minimum = distance;
        }
    }
    size_t offset = 0;
    while (nearest && offset < node->text.length) {
        offset = next_character(node->text, offset);
        --nearest;
    }
    return offset;
}

static const char *text_notice(UiNode *node, Value *argument)
{
    StringBuilder builder = {0};
    if (!string_builder_append(&builder, node->text)) {
        string_builder_destroy(&builder);
        return "out of memory copying UI event text";
    }
    *argument = string_builder_finish(&builder);
    return NULL;
}

static const char *notice(UiNode *node, UiEvent kind, Value value, UiNotices *notices)
{
    if (!node) {
        return NULL;
    }
    ObjectHandle signal = ui_signal(node, kind);
    if (!signal.generation) {
        return NULL;
    }
    if (notices->count >= sizeof notices->local / sizeof *notices->local) {
        bool crossing = !notices->overflow;
        if (!reserve(&notices->overflow, &notices->capacity, notices->count + 1, sizeof *notices->overflow)) {
            return "out of memory queuing UI events";
        }
        if (crossing) {
            memcpy(notices->overflow, notices->local, sizeof notices->local);
        }
    }
    if ((kind == UI_EVENT_CHANGED || kind == UI_EVENT_SUBMITTED) && ui_editable(node)) {
        const char *failure = text_notice(node, &value);
        if (failure) {
            return failure;
        }
    }
    UiNotice *items = notices->overflow ? notices->overflow : notices->local;
    items[notices->count++] = (UiNotice){signal, value};
    return NULL;
}

const char *ui_emit_value(UiNode *node, UiEvent event, UiNotices *notices)
{
    Value argument = {0};
    if (event == UI_EVENT_CHANGED) {
        if (node->kind == UI_CHECKBOX) {
            argument = value_bool(ui_checked(node));
        } else if (node->kind == UI_SLIDER || node->kind == UI_PROGRESSBAR) {
            argument = (Value){VALUE_FLOAT, {.decimal = node->range.value}};
        } else if (node->kind == UI_OPTIONBUTTON) {
            argument = value_integer(ui_selected(node));
        } else if (node->kind == UI_TABPANEL) {
            argument = value_integer(ui_tab_index(node));
        } else if (node->kind == UI_FOLDPANEL) {
            argument = value_bool(ui_expanded(node));
        }
    }
    return notice(node, event, argument, notices);
}

void ui_discard_notices(UiNotices *notices)
{
    const UiNotice *items = ui_notice_items(notices);
    for (size_t i = 0; i < notices->count; ++i) {
        value_release(items[i].argument);
    }
    free(notices->overflow);
    *notices = (UiNotices){0};
}

const UiNotice *ui_notice_items(const UiNotices *notices)
{
    return notices->overflow ? notices->overflow : notices->local;
}

const char *ui_set_composition(UiNode *node, Text text)
{
    if (text_equal(text, node->composition)) {
        return NULL;
    }
    char *copy = text.length ? malloc(text.length) : NULL;
    if (text.length && !copy) {
        return "out of memory storing UI text composition";
    }
    if (copy) {
        memcpy(copy, text.data, text.length);
    }
    free((char *)node->composition.data);
    node->composition = (Text){copy, text.length};
    ui_dirty(node, true);
    return NULL;
}

static const char *replace_selection(UiNode *node, size_t first, size_t last, Text insertion, bool *changed)
{
    size_t inserted = 0;
    for (size_t i = 0; i < insertion.length; ++i) {
        unsigned char ch = (unsigned char)insertion.data[i];
        inserted += ch >= 32 || (node->kind == UI_TEXTAREA && (ch == '\n' || ch == '\t'));
    }
    size_t kept = node->text.length - (last - first);
    if (inserted > 65536 - kept) {
        return "UI text exceeds 65536 bytes";
    }
    size_t length = kept + inserted;
    if (first == last && !inserted) {
        return NULL;
    }
    char *copy = length ? malloc(length) : NULL;
    if (length && !copy) {
        return "out of memory editing UI text";
    }
    if (first) {
        memcpy(copy, node->text.data, first);
    }
    size_t write = first;
    for (size_t i = 0; i < insertion.length; ++i) {
        unsigned char ch = (unsigned char)insertion.data[i];
        if (ch >= 32 || (node->kind == UI_TEXTAREA && (ch == '\n' || ch == '\t'))) {
            copy[write++] = (char)ch;
        }
    }
    if (last < node->text.length) {
        memcpy(copy + write, node->text.data + last, node->text.length - last);
    }
    free((char *)node->text.data);
    node->text = (Text){copy, length};
    node->caret = write;
    node->selection = write;
    ui_dirty(node, true);
    *changed = true;
    return NULL;
}

const char *ui_apply_edit(UiNode *node, const UiEditInput *input, UiNotices *notices, bool *consumed)
{
    size_t start, end;
    selection_range(node, &start, &end);
    size_t caret = node->caret;
    if (input->left) {
        caret = !input->shift && start != end ? start : last_character(node->text, caret);
    } else if (input->right) {
        caret = !input->shift && start != end ? end : next_character(node->text, caret);
    } else if (input->home) {
        caret = line_start(node->text, caret);
    } else if (input->end) {
        caret = line_end(node->text, caret);
    } else if (node->kind == UI_TEXTAREA && (input->up || input->down)) {
        caret = caret_line(node->text, caret, input->down);
    }
    if (input->select_all) {
        node->selection = 0;
        node->caret = node->text.length;
        *consumed = true;
    } else if (caret != node->caret) {
        node->caret = caret;
        if (!input->shift) {
            node->selection = caret;
        }
        *consumed = true;
    }
    selection_range(node, &start, &end);
    const char *failure = NULL;
    bool changed = false;
    if (input->cut || input->backspace || input->delete_key) {
        if (start == end && input->backspace) {
            start = last_character(node->text, start);
        } else if (start == end && input->delete_key) {
            end = next_character(node->text, end);
        }
        failure = replace_selection(node, start, end, (Text){0}, &changed);
    }
    if (!failure && (input->text.length || (node->kind == UI_TEXTAREA && input->activate && !input->submit))) {
        selection_range(node, &start, &end);
        Text text = input->text.length ? input->text : text_from_cstr("\n");
        failure = replace_selection(node, start, end, text, &changed);
    }
    if (!failure && changed) {
        *consumed = true;
        failure = ui_emit_value(node, UI_EVENT_CHANGED, notices);
    }
    if (!failure && (input->submit || (input->activate && node->kind == UI_TEXTBOX))) {
        *consumed = true;
        failure = ui_emit_value(node, UI_EVENT_SUBMITTED, notices);
    }
    return failure;
}

const char *ui_change_focus(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices)
{
    ObjectHandle handle = node ? node->handle : (ObjectHandle){0};
    if (object_handle_equal(handle, interaction->focused)) {
        return NULL;
    }
    UiNode *previous = resolve(context, interaction->focused);
    if (ui_editable(previous)) {
        ui_set_composition(previous, (Text){0});
    }
    interaction->focused = handle;
    const char *failure = notice(previous, UI_EVENT_BLURRED, (Value){0}, notices);
    return failure ? failure : notice(node, UI_EVENT_FOCUSED, (Value){0}, notices);
}

static const char *set_slider(UiNode *node, double value, UiNotices *notices)
{
    UiRange range = node->range;
    range.value = value;
    double before = node->range.value;
    const char *failure = ui_set_range(node, range);
    return failure || before == node->range.value ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

static const char *option_move(UiNode *node, int direction, UiNotices *notices)
{
    if (node->choice_count < 2) {
        return NULL;
    }
    int64_t count = (int64_t)node->choice_count;
    int64_t selected = (ui_selected(node) + direction + count) % count;
    const char *failure = ui_select(node, selected);
    return failure ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

static const char *select_tab(UiNode *node, int64_t index, UiNotices *notices)
{
    if (ui_tab_index(node) == index) return NULL;
    const char *failure = ui_select_tab(node, index);
    return failure ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

static const char *move_tab(UiNode *node, int direction, UiNotices *notices)
{
    int64_t current = ui_tab_index(node), count = (int64_t)node->child_count;
    int64_t start = current >= 0 ? current : direction < 0 ? 0 : -1;
    for (int64_t i = 1; i <= count; ++i) {
        int64_t index = (start + direction * i + count) % count;
        const UiNode *tab = node->children[index];
        if (tab->style.visible && tab->style.enabled) return select_tab(node, index, notices);
    }
    return NULL;
}

const char *ui_activate(UiNode *node, UiNotices *notices)
{
    if (!ui_focusable(node)) {
        return NULL;
    }
    if (ui_pressable(node)) {
        return notice(node, UI_EVENT_PRESSED, (Value){0}, notices);
    }
    if (node->kind == UI_CHECKBOX) {
        node->range.value = ui_checked(node) ? 0 : 1;
        return ui_emit_value(node, UI_EVENT_CHANGED, notices);
    }
    if (node->kind == UI_OPTIONBUTTON) {
        return option_move(node, 1, notices);
    }
    if (node->kind == UI_FOLDPANEL) {
        ui_set_expanded(node, !ui_expanded(node));
        return ui_emit_value(node, UI_EVENT_CHANGED, notices);
    }
    if (node->kind == UI_TABPANEL) return move_tab(node, 1, notices);
    return NULL;
}

typedef struct {
    UiNode *first, *last, *next, *previous;
    const UiNode *current;
    bool encountered;
} FocusSearch;

static void scan_focus(UiNode *node, FocusSearch *search)
{
    if (!node->style.visible || !node->style.enabled) {
        return;
    }
    if (ui_can_focus(node)) {
        if (!search->first) {
            search->first = node;
        }
        if (search->current == node) {
            search->encountered = true;
            search->previous = search->last;
        } else if (search->encountered && !search->next) {
            search->next = node;
        }
        search->last = node;
    }
    if (node->kind == UI_TABPANEL) {
        UiNode *active = ui_pages(node)->active;
        if (active) scan_focus(active, search);
    } else if (node->kind != UI_FOLDPANEL || ui_expanded(node)) {
        for (size_t i = 0; i < node->child_count; ++i) scan_focus(node->children[i], search);
    }
}

static UiNode *next_focus(UiNode *root, const UiNode *current, bool previous)
{
    FocusSearch search = {.current = current};
    if (ui_participates(root)) scan_focus(root, &search);
    return previous ? (search.previous ? search.previous : search.last) : (search.next ? search.next : search.first);
}

static const char *hit_node(UiNode *node, Rect clip, Vec2 point, UiNode **result);

static const char *hit_children(UiNode *node, Rect clip, Vec2 point, UiNode **result)
{
    if (!ui_contains_point(clip, point)) return NULL;
    if (!ui_paint_order(node)) return "out of memory ordering UI hit targets";
    const char *failure = NULL;
    for (size_t i = node->child_count; i > 0 && !*result && !failure; --i) {
        failure = hit_node(node->paint[i - 1].node, clip, point, result);
    }
    return failure;
}

static const char *hit_page_panel(UiNode *node, Rect clip, Vec2 point, UiNode **result)
{
    if (ui_contains_point(clip, point)) {
        size_t index = ui_header_at(node, point);
        if (index != SIZE_MAX) {
            ui_pages(node)->hovered = index;
            *result = node;
            return NULL;
        }
    }
    if (node->style.clip) clip = ui_intersection(ui_page_body(node), clip);
    if (node->kind == UI_TABPANEL) {
        UiNode *active = ui_pages(node)->active;
        return active ? hit_node(active, clip, point, result) : NULL;
    }
    return ui_expanded(node) ? hit_children(node, clip, point, result) : NULL;
}

static const char *hit_node(UiNode *node, Rect clip, Vec2 point, UiNode **result)
{
    if (!node->style.visible || !node->style.enabled || !ui_contains_point(clip, point)) return NULL;
    Rect content = node->style.clip ? ui_intersection(ui_content_bounds(node), clip) : clip;
    if (ui_has_header(node->kind)) return hit_page_panel(node, content, point, result);
    bool split = ui_split_kind(node->kind);
    bool divider = split && node->visible_children == 2;
    if (divider && ui_contains_point(content, point) && ui_contains_point(ui_split_divider(node), point)) {
        *result = node;
        return NULL;
    }
    const char *failure = hit_children(node, content, point, result);
    if (!failure && !*result && ui_contains_point(node->bounds, point) &&
        ((!split && ui_can_focus(node)) || node->kind == UI_SCROLL || node->kind == UI_LISTVIEW)) {
        *result = node;
    }
    return failure;
}

void ui_reveal_focus(const UiNode *node)
{
    if (!node || node->bounds.width <= 0 || node->bounds.height <= 0) {
        return;
    }
    Rect area = node->bounds;
    for (UiNode *parent = node->parent; parent; parent = parent->parent) {
        if (parent->kind == UI_SCROLL || parent->kind == UI_LISTVIEW) {
            Rect clip = ui_content_bounds(parent);
            Vec2 scroll = parent->scroll;
            if (area.x < clip.x) {
                scroll.x = fmax(0, scroll.x + area.x - clip.x);
            } else if (area.x + area.width > clip.x + clip.width) {
                scroll.x += area.x + area.width - clip.x - clip.width;
            }
            if (area.y < clip.y) {
                scroll.y = fmax(0, scroll.y + area.y - clip.y);
            } else if (area.y + area.height > clip.y + clip.height) {
                scroll.y += area.y + area.height - clip.y - clip.height;
            }
            area.x -= scroll.x - parent->scroll.x;
            area.y -= scroll.y - parent->scroll.y;
            ui_set_scroll(parent, scroll);
        }
    }
}

static const char *pointer_input(UiInteraction *interaction, UiNode *root, const UiInputFrame *input,
                                 UiResolve resolve, void *context, UiNotices *notices, bool *consumed)
{
    UiNode *hit = NULL;
    const char *failure = input->pointer_present && ui_participates(root) ?
        hit_node(root, input->viewport, input->pointer, &hit) : NULL;
    if (failure) {
        return failure;
    }
    interaction->hovered = hit ? hit->handle : (ObjectHandle){0};
    if (hit && (input->wheel.x != 0 || input->wheel.y != 0)) {
        for (UiNode *target = hit; target; target = target->parent) {
            if (target->kind == UI_SCROLL || target->kind == UI_LISTVIEW) {
                Vec2 offset = {fmax(0, target->scroll.x - input->wheel.x * 32),
                               fmax(0, target->scroll.y - input->wheel.y * 32)};
                *consumed = true;
                return ui_set_scroll(target, offset);
            }
        }
    }
    if (input->pointer_pressed) {
        UiNode *focus = ui_focusable(hit) ? hit : NULL;
        failure = ui_change_focus(interaction, focus, resolve, context, notices);
        interaction->pressed = focus ? focus->handle : (ObjectHandle){0};
        *consumed |= focus != NULL;
        if (ui_editable(focus)) {
            Vec2 origin = ui_text_origin(focus);
            double x = input->pointer.x - origin.x, y = input->pointer.y - origin.y;
            focus->caret = pick_caret(focus, x, y);
            focus->selection = focus->caret;
        } else if (focus && ui_is_split(focus)) {
            Rect gap = ui_split_divider(focus);
            interaction->split_grab = ui_split_horizontal(focus) ? input->pointer.x - gap.x - gap.width * 0.5 :
                                                                     input->pointer.y - gap.y - gap.height * 0.5;
        } else if (focus && ui_has_header(focus->kind)) {
            UiPageLayout *pages = ui_pages(focus);
            pages->pressed = pages->hovered;
        }
    }
    UiNode *pressed = resolve(context, interaction->pressed);
    if (!failure && ui_focusable(pressed) && ui_inside_tree(pressed, root)) {
        if (ui_is_split(pressed) && !input->pointer_canceled && input->pointer_present &&
            (input->pointer_down || input->pointer_released) && !input->pointer_pressed) {
            Rect content = ui_content_bounds(pressed), gap = ui_split_divider(pressed);
            bool horizontal = ui_split_horizontal(pressed);
            double gap_size = horizontal ? gap.width : gap.height;
            double travel = (horizontal ? content.width : content.height) - gap_size;
            double pointer = horizontal ? input->pointer.x - content.x : input->pointer.y - content.y;
            if (travel > 0) {
                double fraction = (pointer - interaction->split_grab - gap_size * 0.5) / travel;
                failure = ui_set_split(pressed, fmax(0, fmin(1, fraction)));
            }
            *consumed = true;
        } else if (pressed->kind == UI_SLIDER && (input->pointer_down || input->pointer_pressed)) {
            Rect content = ui_content_bounds(pressed);
            double radius = fmin(5, fmin(content.width, content.height) * 0.5);
            double travel = content.width - 2 * radius;
            double ratio = travel > 0 ? (input->pointer.x - content.x - radius) / travel : 0;
            failure = set_slider(pressed, pressed->range.minimum + ratio * (pressed->range.maximum - pressed->range.minimum), notices);
            *consumed = true;
        } else if (!input->pointer_canceled && input->pointer_released && pressed == hit) {
            if (pressed->kind == UI_TABPANEL) {
                const UiPageLayout *pages = ui_pages(pressed);
                if (pages->pressed == pages->hovered && pages->hovered < pages->count) {
                    size_t child = pages->headers[pages->hovered].child_index;
                    if (pressed->children[child]->style.enabled) failure = select_tab(pressed, (int64_t)child, notices);
                }
            } else {
                failure = ui_activate(pressed, notices);
            }
            *consumed = true;
        }
    }
    if (input->pointer_released || input->pointer_canceled || !input->pointer_down) {
        interaction->pressed = (ObjectHandle){0};
    }
    return failure;
}

const char *ui_update(UiInteraction *interaction, UiNode *root, UiInputFrame input, UiResolve resolve, void *context,
                     UiNotices *notices, bool *consumed)
{
    *consumed = false;
    UiNode *focused = resolve(context, interaction->focused);
    if (!object_handle_equal(interaction->root, root->handle)) {
        interaction->root = root->handle;
        interaction->hovered = interaction->pressed = (ObjectHandle){0};
    }
    if (!ui_inside_tree(focused, root) || !ui_focusable(focused)) {
        const char *failure = ui_change_focus(interaction, NULL, resolve, context, notices);
        if (failure) {
            return failure;
        }
    }
    const char *failure = pointer_input(interaction, root, &input, resolve, context, notices, consumed);
    if (failure) {
        return failure;
    }
    focused = resolve(context, interaction->focused);
    bool horizontal = input.left || input.right;
    bool vertical = input.up || input.down;
    bool slider = focused && focused->kind == UI_SLIDER;
    bool options = focused && focused->kind == UI_OPTIONBUTTON;
    bool multiline = focused && focused->kind == UI_TEXTAREA;
    if (focused && focused->kind == UI_TABPANEL && horizontal && !input.next && !input.previous) {
        *consumed = true;
        return move_tab(focused, input.left ? -1 : 1, notices);
    }
    if (focused && ui_is_split(focused) && !input.next && !input.previous &&
        (ui_split_horizontal(focused) ? horizontal : vertical)) {
        bool decrease = ui_split_horizontal(focused) ? input.left : input.up;
        double desired = ui_layout_options(focused).split + (decrease ? -0.05 : 0.05);
        *consumed = true;
        return ui_set_split(focused, fmax(0, fmin(1, desired)));
    }
    if (input.next || input.previous || (vertical && !multiline) ||
        (horizontal && !slider && !options && !ui_editable(focused))) {
        UiNode *next = next_focus(root, focused, input.previous || input.up || input.left);
        failure = ui_change_focus(interaction, next, resolve, context, notices);
        if (!failure && next) {
            ui_reveal_focus(next);
            *consumed = true;
        }
        return failure;
    }
    if (ui_editable(focused)) {
        return NULL;
    }
    if (focused && horizontal && (slider || options)) {
        int direction = input.left ? -1 : 1;
        *consumed = true;
        if (options) {
            return option_move(focused, direction, notices);
        }
        UiRange r = focused->range;
        double increment = r.step > 0 ? r.step : (r.maximum - r.minimum) / 20;
        return set_slider(focused, r.value + direction * increment, notices);
    }
    if (focused && input.activate) {
        *consumed = true;
        return ui_activate(focused, notices);
    }
    return NULL;
}
