#include "ui_input.h"
#include "ui_internal.h"
#include "string_value.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

bool ui_editable(const UiNode *node)
{
    return node && (node->kind == UI_TEXTBOX || node->kind == UI_TEXTAREA || node->kind == UI_SPINBOX);
}

UiEditor *ui_create_editor(UiNode *node)
{
    if (!node->editor) {
        node->editor = calloc(1, sizeof *node->editor);
        ui_reset_caret_affinity(node);
    }
    return node->editor;
}

void ui_reset_caret_affinity(UiNode *node)
{
    if (!node->editor) return;
    node->editor->caret_index = SIZE_MAX;
    node->editor->anchor_index = SIZE_MAX;
    node->editor->vertical = false;
}

bool ui_editing_layout_stale(const UiNode *node)
{
    return node->measure_dirty || !node->editor;
}

bool ui_pressable(const UiNode *node)
{
    return node && ui_event_supported(node->kind, UI_EVENT_PRESSED);
}

bool ui_focusable(const UiNode *node)
{
    if (!node || (!ui_can_focus(node) && !ui_overlay_kind(node->kind))) {
        return false;
    }
    for (const UiNode *item = node; item; item = item->parent) {
        if (!ui_participates(item) || !item->style.enabled || (item->private_child && ui_has_items(item->parent)) ||
            item->kind == UI_TOOLTIP ||
            (ui_overlay_kind(item->kind) && !ui_overlay_open(item))) {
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

uint32_t ui_text_clusters(Text text)
{
    uint32_t clusters = 0;
    for (size_t i = 0; i < text.length; ++i) {
        char byte = text.data[i];
        if (!continuation(byte) && (byte != '\n' || !i || text.data[i - 1] != '\r')) ++clusters;
    }
    return clusters;
}

static size_t caret_at(const TextCaretMap *carets, size_t offset, size_t preferred)
{
    if (preferred < carets->count && carets->stops[preferred].offset == offset) return preferred;
    size_t last = SIZE_MAX;
    for (size_t i = 0; i < carets->count; ++i) {
        if (carets->stops[i].offset != offset) continue;
        if (carets->stops[i].leading) return i;
        last = i;
    }
    return last;
}

static Vec2 editing_caret(const UiNode *node)
{
    const UiComposition *composition = ui_composition(node);
    const TextLayout *layout = ui_display_glyphs(node);
    bool preedit = layout != &node->glyphs;
    Text text = preedit ? composition->preview : node->text;
    size_t offset = preedit ? composition->first + composition->cursor : node->caret;
    if (node->editor) {
        const TextCaretMap *carets = ui_display_carets(node);
        size_t index = caret_at(carets, offset, preedit ? SIZE_MAX : node->editor->caret_index);
        if (index != SIZE_MAX) return carets->stops[index].position;
    }
    // A native IME can put its cursor within a grapheme during composition.
    uint32_t character = ui_text_clusters((Text){text.data, offset});
    const TextGlyph *best = NULL;
    double baseline = layout->ascent > 0 ? layout->ascent : layout->size;
    for (size_t i = 0; i < layout->count; ++i) {
        const TextGlyph *glyph = layout->glyphs + i;
        if (glyph->cluster <= character && character < glyph->through && glyph->advance > 0) {
            double fraction = (double)(character - glyph->cluster) / (glyph->through - glyph->cluster);
            return (Vec2){glyph->x + (glyph->rtl ? 1 - fraction : fraction) * glyph->advance, glyph->y};
        }
        if (glyph->through <= character && glyph->advance > 0 && (!best || glyph->through > best->through)) {
            best = glyph;
        }
    }
    uint32_t before = best ? best->through : 0;
    double lines = 0;
    while (character > before && offset) {
        offset = last_character(text, offset);
        char ch = text.data[offset];
        if (ch == '\n' && offset && text.data[offset - 1] == '\r') --offset;
        lines += ch == '\n' || ch == '\r';
        --character;
    }
    return (Vec2){best && lines == 0 ? best->x + (best->rtl ? 0 : best->advance) : 0,
                  (best ? best->y : baseline) + lines * layout->line_height};
}

Vec2 ui_reveal_editing_caret(UiNode *node, Rect content, Vec2 *origin, double width)
{
    Vec2 cursor = editing_caret(node);
    double x = origin->x + cursor.x, y = origin->y + cursor.y;
    double height = fmin(content.height, node->glyphs.size);
    double right = content.x + fmax(0, content.width - width);
    double bottom = content.y + fmax(0, content.height - 2);
    Vec2 previous = node->text_scroll;
    node->text_scroll.x = fmax(0, previous.x + (x - fmax(content.x, fmin(right, x))));
    node->text_scroll.y = fmax(0, previous.y + (y - fmax(content.y + height, fmin(bottom, y))));
    origin->x += previous.x - node->text_scroll.x;
    origin->y += previous.y - node->text_scroll.y;
    return (Vec2){origin->x + cursor.x, origin->y + cursor.y};
}

Rect ui_editing_area(UiNode *node, double *caret)
{
    Rect content = ui_content_bounds(node);
    Vec2 origin = ui_text_origin(node);
    const UiPartRule *rule = ui_part_rule(node, UI_PART_CARET, UI_PART_FOCUSED, UI_PART_NORMAL);
    Vec2 cursor = ui_reveal_editing_caret(node, content, &origin, ui_part_line_thickness(rule, false));
    double height = fmin(content.height, node->glyphs.size);
    *caret = fmax(0, fmin(content.width, cursor.x - content.x));
    double y = cursor.y - node->glyphs.size;
    y = fmax(content.y, fmin(content.y + content.height - height, y));
    return (Rect){content.x, y, content.width, height};
}

static void pick_caret(UiNode *node, Vec2 point)
{
    if (!node->editor) return;
    const UiComposition *composition = ui_composition(node);
    const TextLayout *layout = ui_display_glyphs(node);
    const TextCaretMap *carets = ui_display_carets(node);
    size_t nearest = 0;
    double row_distance = INFINITY, column_distance = INFINITY;
    for (size_t i = 0; i < carets->count; ++i) {
        Vec2 at = carets->stops[i].position;
        double dy = fabs(point.y - at.y + layout->size * 0.35);
        double dx = fabs(point.x - at.x);
        if (dy < row_distance || (dy == row_distance && (dx < column_distance ||
            (dx == column_distance && point.x > at.x)))) {
            nearest = i;
            row_distance = dy;
            column_distance = dx;
        }
    }
    if (!carets->count) return;
    size_t offset = carets->stops[nearest].offset;
    if (layout != &node->glyphs && offset > composition->first) {
        size_t end = composition->first + composition->text.length;
        offset = offset < end ? composition->first : offset - composition->text.length + composition->replaced;
    }
    node->caret = offset;
    node->editor->caret_index = layout == &node->glyphs ? nearest : SIZE_MAX;
    if (layout != &node->glyphs) {
        const TextCaretMap *committed = &node->editor->carets;
        size_t best = SIZE_MAX, distance = SIZE_MAX;
        for (size_t i = 0; i < committed->count; ++i) {
            size_t at = committed->stops[i].offset;
            size_t delta = at > offset ? at - offset : offset - at;
            if (delta < distance) {
                best = i;
                distance = delta;
            }
        }
        if (best != SIZE_MAX) {
            node->caret = committed->stops[best].offset;
            node->editor->caret_index = best;
        }
    }
    node->editor->vertical = false;
}

static const char *text_notice(Text text, Value *argument)
{
    StringBuilder builder = {0};
    if (!string_builder_append(&builder, text)) {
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
    if (!signal.generation || ui_item_content(node)) {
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
    if (kind == UI_EVENT_SUBMITTED || (ui_editable(node) && kind == UI_EVENT_CHANGED && node->kind != UI_SPINBOX)) {
        Text text = node->kind == UI_FILEDIALOG ? ui_file_dialog_result(node) : node->text;
        const char *failure = text_notice(text, &value);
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
        if (ui_overlay_kind(node->kind)) {
            argument = value_bool(ui_overlay_open(node));
        } else if (ui_toggleable(node)) {
            argument = value_bool(ui_checked(node));
        } else if (ui_range_kind(node->kind)) {
            argument = (Value){VALUE_FLOAT, {.decimal = node->range.value}};
        } else if (ui_color_kind(node->kind)) {
            argument = (Value){VALUE_COLOR, {.color = ui_color(node)}};
        } else if (node->kind == UI_OPTIONBUTTON || node->kind == UI_MENUBUTTON) {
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

bool ui_composing(const UiNode *node)
{
    return node && ui_composition(node);
}

void ui_clear_composition(UiNode *node)
{
    if (!node) return;
    UiComposition *composition = ui_composition(node);
    if (!composition) return;
    node->text_scroll = composition->scroll;
    free((char *)composition->preview.data);
    text_layout_destroy(&composition->glyphs);
    text_caret_map_destroy(&composition->carets);
    free(composition);
    node->editor->composition = NULL;
}

const char *ui_set_composition(UiNode *node, Text text, int64_t start, int64_t length)
{
    if (!text.length) {
        ui_clear_composition(node);
        return NULL;
    }
    UiEditor *editor = ui_create_editor(node);
    if (!editor) return "out of memory creating text editor";
    UiComposition *composition = editor->composition;
    if (!composition || !text_equal(composition->text, text)) {
        UiComposition *replacement = calloc(1, sizeof *replacement + text.length);
        if (!replacement) return "out of memory storing UI text composition";
        replacement->scroll = composition ? composition->scroll : node->text_scroll;
        memcpy(replacement + 1, text.data, text.length);
        replacement->text = (Text){(const char *)(replacement + 1), text.length};
        ui_clear_composition(node);
        editor->composition = composition = replacement;
        ui_dirty(node, true);
    }
    size_t cursor = start < 0 ? text.length : 0;
    for (; start > 0 && cursor < text.length; --start) cursor = next_character(text, cursor);
    composition->cursor = cursor;
    for (; length > 0 && cursor < text.length; --length) cursor = next_character(text, cursor);
    composition->selection_end = cursor;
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
    Text edited = {copy, length};
    size_t caret;
    const char *failure = text_grapheme_snap(edited, write, &caret);
    if (failure) {
        free(copy);
        return failure;
    }
    free((char *)node->text.data);
    node->text = edited;
    node->caret = caret;
    node->selection = caret;
    ui_reset_caret_affinity(node);
    ui_dirty(node, true);
    *changed = true;
    return NULL;
}

static const char *set_range_value(UiNode *node, double value, UiNotices *notices);

static double spin_draft(const UiNode *node)
{
    Value parsed, decimal;
    if (!value_convert(value_string(node->text), text_from_cstr("number"), &parsed) &&
        !value_coerce(parsed, TYPE_FLOAT, &decimal)) {
        return fmax(node->range.minimum, fmin(node->range.maximum, decimal.as.decimal));
    }
    return node->range.value;
}

static const char *commit_spin_value(UiNode *node, UiNotices *notices)
{
    return set_range_value(node, spin_draft(node), notices);
}

static const char *spin_step(UiNode *node, int direction, UiNotices *notices)
{
    UiRange range = node->range;
    double step = range.step > 0 ? range.step : 1;
    return set_range_value(node, spin_draft(node) + direction * step, notices);
}

static size_t line_edge(const TextCaretMap *carets, size_t index, bool right)
{
    double baseline = carets->stops[index].position.y;
    if (right) {
        while (index + 1 < carets->count && carets->stops[index + 1].position.y == baseline) ++index;
    } else {
        while (index && carets->stops[index - 1].position.y == baseline) --index;
    }
    return index;
}

static size_t horizontal_caret(const TextCaretMap *carets, size_t index, bool right)
{
    if ((right && index + 1 < carets->count) || (!right && index)) {
        size_t adjacent = right ? index + 1 : index - 1;
        if (carets->stops[adjacent].position.y == carets->stops[index].position.y) return adjacent;
    }
    bool forward = right != carets->stops[index].paragraph_rtl;
    if (forward) {
        size_t last = line_edge(carets, index, true);
        if (last + 1 < carets->count) return line_edge(carets, last + 1, carets->stops[last + 1].paragraph_rtl);
    } else {
        size_t first = line_edge(carets, index, false);
        if (first) return line_edge(carets, first - 1, !carets->stops[first - 1].paragraph_rtl);
    }
    return index;
}

static size_t vertical_caret(const TextCaretMap *carets, size_t index, double column, bool down)
{
    size_t edge = line_edge(carets, index, down);
    if (down ? edge + 1 == carets->count : edge == 0) return index;
    size_t adjacent = down ? edge + 1 : edge - 1;
    size_t first = line_edge(carets, adjacent, false), last = line_edge(carets, adjacent, true);
    size_t nearest = first;
    double distance = INFINITY;
    for (size_t i = first; i <= last; ++i) {
        double dx = fabs(carets->stops[i].position.x - column);
        if (dx < distance) {
            distance = dx;
            nearest = i;
        }
    }
    return nearest;
}

static size_t move_visual_caret(UiNode *node, size_t index, const UiEditInput *input)
{
    UiEditor *editor = node->editor;
    const TextCaretMap *carets = &editor->carets;
    if (input->left || input->right) {
        editor->vertical = false;
        if (!input->shift && node->caret != node->selection) {
            size_t anchor = caret_at(carets, node->selection, editor->anchor_index);
            if (anchor != SIZE_MAX) return (input->right == (anchor > index)) ? anchor : index;
        }
        return horizontal_caret(carets, index, input->right);
    }
    if (input->home || input->end) {
        editor->vertical = false;
        return line_edge(carets, index, input->end != carets->stops[index].paragraph_rtl);
    }
    if (node->kind == UI_TEXTAREA && (input->up || input->down)) {
        if (!editor->vertical) editor->column = carets->stops[index].position.x;
        editor->vertical = true;
        return vertical_caret(carets, index, editor->column, input->down);
    }
    return index;
}

const char *ui_apply_edit(UiNode *node, const UiEditInput *input, UiNotices *notices, bool *consumed)
{
    if (input->cancel && node->select_on_focus && node->kind == UI_SPINBOX) {
        const char *failure = set_range_value(node, node->range.value, notices);
        if (failure) return failure;
        node->selection = 0;
        node->caret = node->text.length;
        ui_reset_caret_affinity(node);
        *consumed = true;
        return NULL;
    }
    size_t start, end;
    selection_range(node, &start, &end);
    size_t caret = node->caret;
    bool movement = input->left || input->right || input->home || input->end ||
                    (node->kind == UI_TEXTAREA && (input->up || input->down));
    UiEditor *editor = node->editor;
    if (input->select_all) {
        node->selection = 0;
        node->caret = node->text.length;
        ui_reset_caret_affinity(node);
        *consumed = true;
    } else if (movement) {
        size_t previous = editor && !node->measure_dirty ? caret_at(&editor->carets, caret, editor->caret_index) : SIZE_MAX;
        size_t next = previous;
        if (previous != SIZE_MAX) {
            next = move_visual_caret(node, previous, input);
            caret = editor->carets.stops[next].offset;
        } else if (input->left || input->right) {
            if (!input->shift && start != end) {
                caret = input->right ? end : start;
            } else {
                const char *failure = text_grapheme_step(node->text, caret, input->right, &caret);
                if (failure) return failure;
            }
        } else if (input->home || input->end) {
            caret = input->end ? line_end(node->text, caret) : line_start(node->text, caret);
        }
        *consumed |= caret != node->caret || next != previous || (!input->shift && start != end);
        node->caret = caret;
        if (!input->shift) {
            node->selection = caret;
            if (editor) editor->anchor_index = next;
        }
        if (editor) editor->caret_index = next;
    }
    selection_range(node, &start, &end);
    const char *failure = NULL;
    bool changed = false;
    if (input->cut || input->backspace || input->delete_key) {
        if (start == end && input->backspace) {
            failure = text_grapheme_step(node->text, start, false, &start);
        } else if (start == end && input->delete_key) {
            failure = text_grapheme_step(node->text, end, true, &end);
        }
        if (!failure) failure = replace_selection(node, start, end, (Text){0}, &changed);
    }
    if (!failure && (input->text.length || (node->kind == UI_TEXTAREA && input->activate && !input->submit))) {
        selection_range(node, &start, &end);
        Text text = input->text.length ? input->text : text_from_cstr("\n");
        failure = replace_selection(node, start, end, text, &changed);
    }
    if (!failure && changed) {
        *consumed = true;
        if (node->kind != UI_SPINBOX) failure = ui_emit_value(node, UI_EVENT_CHANGED, notices);
    }
    if (!failure && (input->submit || (input->activate && (node->kind == UI_TEXTBOX || node->kind == UI_SPINBOX)))) {
        *consumed = true;
        if (node->kind == UI_SPINBOX) failure = commit_spin_value(node, notices);
        if (!failure) failure = ui_emit_value(node, UI_EVENT_SUBMITTED, notices);
    }
    return failure;
}

static const UiOverlayEntry *transient_overlay(const UiInteraction *interaction)
{
    // A control popup occupies the top layer while its owner keeps keyboard focus.
    if (!interaction->overlay_count) return NULL;
    const UiOverlayEntry *top = &interaction->overlays[interaction->overlay_count - 1];
    return top->transient ? top : NULL;
}

static size_t retained_layer_count(const UiInteraction *interaction)
{
    return interaction->overlay_count - (transient_overlay(interaction) != NULL);
}

static void close_transient(UiInteraction *interaction)
{
    if (transient_overlay(interaction)) --interaction->overlay_count;
    interaction->color_capture = 0;
}

void ui_close_choice_popup(UiInteraction *interaction, const UiNode *node)
{
    const UiOverlayEntry *top = transient_overlay(interaction);
    if (top && object_handle_equal(top->node, node->handle)) close_transient(interaction);
}

static size_t focus_layer(const UiInteraction *interaction, const UiNode *node, UiResolve resolve, void *context)
{
    for (size_t i = retained_layer_count(interaction); i > 0; --i) {
        UiNode *layer = resolve(context, interaction->overlays[i - 1].node);
        if (ui_inside_tree(node, layer)) return i - 1;
    }
    return SIZE_MAX;
}

static const char *picker_finish_entry(UiNode *node, bool keep_invalid, UiNotices *notices);

const char *ui_change_focus(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices)
{
    ObjectHandle handle = node ? node->handle : (ObjectHandle){0};
    if (object_handle_equal(handle, interaction->focused)) {
        return NULL;
    }
    UiNode *previous = resolve(context, interaction->focused);
    if (previous && previous->kind == UI_SPINBOX) {
        const char *failure = commit_spin_value(previous, notices);
        if (failure) return failure;
    }
    if (ui_picker_editing(previous)) {
        const char *failure = picker_finish_entry(previous, false, notices);
        if (failure) return failure;
    }
    if (ui_editable(previous)) {
        ui_clear_composition(previous);
    }
    close_transient(interaction);
    interaction->focused = handle;
    if (node && node->select_on_focus) {
        node->selection = 0;
        node->caret = node->text.length;
        ui_reset_caret_affinity(node);
    }
    size_t layer = focus_layer(interaction, node, resolve, context);
    if (layer != SIZE_MAX) interaction->overlays[layer].last_focus = handle;
    const char *failure = notice(previous, UI_EVENT_BLURRED, (Value){0}, notices);
    return failure ? failure : notice(node, UI_EVENT_FOCUSED, (Value){0}, notices);
}

const char *ui_set_select_on_focus(UiNode *node, bool enabled)
{
    if (node->kind != UI_TEXTBOX && node->kind != UI_SPINBOX) return "expected a TextBox or SpinBox";
    node->select_on_focus = enabled;
    return NULL;
}

bool ui_edit_cancel_first(const UiNode *node)
{
    return ui_picker_editing(node) || (node && node->kind == UI_SPINBOX && node->select_on_focus);
}

static const char *set_range_value(UiNode *node, double value, UiNotices *notices)
{
    UiRange range = node->range;
    range.value = value;
    double before = node->range.value;
    const char *failure = ui_set_range(node, range);
    return failure || before == node->range.value ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

const char *ui_set_toggle_value(UiNode *node, bool checked, UiNotices *notices)
{
    UiNode *cleared;
    bool previous = ui_checked(node);
    const char *failure = ui_change_checked(node, checked, &cleared);
    if (!failure && cleared) failure = ui_emit_value(cleared, UI_EVENT_CHANGED, notices);
    if (!failure && previous != checked) failure = ui_emit_value(node, UI_EVENT_CHANGED, notices);
    return failure;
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
        if (!ui_overlay_kind(tab->kind) && tab->style.visible && tab->style.enabled) return select_tab(node, index, notices);
    }
    return NULL;
}

const char *ui_emit_item_change(UiNode *node, int64_t id, UiNotices *notices)
{
    return notice(node, UI_EVENT_CHANGED, value_integer(id), notices);
}

const char *ui_change_item_selection(UiNode *node, int64_t id, bool selected, UiNotices *notices)
{
    bool changed;
    const char *failure = ui_select_item(node, id, selected, &changed);
    return !failure && changed ? ui_emit_item_change(node, id, notices) : failure;
}

static const char *activate_item(UiNode *node, UiCollection *collection, UiNotices *notices)
{
    size_t index = collection->active;
    if (index >= collection->count || collection->items[index].disabled) return NULL;
    int64_t id = collection->items[index].id;
    const char *failure = ui_change_item_selection(node, id, true, notices);
    return failure ? failure : notice(node, UI_EVENT_ACTIVATED, value_integer(id), notices);
}

const char *ui_change_item_expansion(UiNode *node, int64_t id, bool expanded, UiNotices *notices)
{
    bool changed;
    const char *failure = ui_set_item_expanded(node, id, expanded, &changed);
    return !failure && changed ? notice(node, UI_EVENT_EXPANSION_CHANGED, value_integer(id), notices) : failure;
}

static const char *focus_collection_item(UiNode *node, UiCollection *collection, size_t index, UiNotices *notices)
{
    collection->active = index;
    if (!collection->multiple) return ui_change_item_selection(node, collection->items[index].id, true, notices);
    ui_collection_reveal(node, index);
    return NULL;
}

static const char *move_tree_branch(UiNode *node, UiCollection *collection, bool left, UiNotices *notices)
{
    size_t index = collection->active;
    UiTreeLink *links = collection->tree->links, *link = links + index;
    bool disabled = collection->items[index].disabled;
    if (!disabled && link->child != SIZE_MAX && left == link->expanded)
        return ui_change_item_expansion(node, collection->items[index].id, !left, notices);
    if (!left && !link->expanded) return NULL;
    size_t next = left ? link->parent : link->child;
    while (next != SIZE_MAX && collection->items[next].disabled)
        next = left ? links[next].parent : links[next].next;
    return next == SIZE_MAX ? NULL : focus_collection_item(node, collection, next, notices);
}

static const char *move_collection(UiNode *node, const UiInputFrame *input, UiNotices *notices)
{
    UiCollection *collection = node->node_overrides->collection;
    size_t count = ui_collection_visible_count(collection);
    if (!count) return NULL;
    size_t active = ui_collection_row(collection, collection->active);
    if (collection->tree && active != SIZE_MAX && (input->left || input->right) &&
        !(input->up || input->down || input->home || input->end))
        return move_tree_branch(node, collection, input->left, notices);
    int64_t step = input->up || input->down ? (int64_t)collection->columns : 1;
    if (input->home || input->end) step = 1;
    if (input->up || input->left || input->end) step = -step;
    int64_t row = active < count ? (int64_t)active + step : step > 0 ? 0 : (int64_t)count - 1;
    if (input->home || input->end) row = input->home ? 0 : (int64_t)count - 1;
    for (; row >= 0 && (uint64_t)row < count; row += step) {
        size_t index = ui_collection_index(collection, (size_t)row);
        if (!collection->items[index].disabled) return focus_collection_item(node, collection, index, notices);
    }
    return NULL;
}

const char *ui_activate(UiNode *node, UiNotices *notices)
{
    if (!ui_focusable(node)) {
        return NULL;
    }
    if (ui_has_items(node)) return activate_item(node, node->node_overrides->collection, notices);
    if (ui_toggleable(node)) {
        const char *failure = ui_set_toggle_value(node, !ui_checked(node), notices);
        if (failure || !ui_pressable(node)) return failure;
    }
    if (ui_pressable(node)) {
        return notice(node, UI_EVENT_PRESSED, (Value){0}, notices);
    }
    if (node->kind == UI_OPTIONBUTTON) {
        return option_move(node, 1, notices);
    }
    if (node->kind == UI_FOLDPANEL) {
        ui_set_expanded(node, !ui_expanded(node));
        return ui_emit_value(node, UI_EVENT_CHANGED, notices);
    }
    if (node->kind == UI_TABPANEL) return move_tab(node, 1, notices);
    if (node->kind == UI_SPINBOX) return commit_spin_value(node, notices);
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
        size_t first = ui_collection(node) ? node->private_children : 0;
        for (size_t i = first; i < node->child_count; ++i) {
            if (ui_in_flow(node->children[i])) scan_focus(node->children[i], search);
        }
    }
}

static UiNode *next_focus(UiNode *root, const UiNode *current, bool previous)
{
    FocusSearch search = {.current = current};
    if (ui_participates(root)) scan_focus(root, &search);
    return previous ? (search.previous ? search.previous : search.last) : (search.next ? search.next : search.first);
}

void ui_dispose_interaction(UiInteraction *interaction)
{
    free(interaction->overlays);
    *interaction = (UiInteraction){0};
}

bool ui_overlay_path_visible(const UiNode *node, const UiNode *root, bool sample)
{
    if (!ui_inside_tree(node, root)) return false;
    for (const UiNode *item = node; item; item = item->parent) {
        if (!ui_participates(item) || !item->style.enabled || (item->private_child && ui_has_items(item->parent)) ||
            (item != node && ui_overlay_kind(item->kind) && !ui_overlay_open(item) &&
             (!sample || item->kind == UI_TOOLTIP))) return false;
    }
    return true;
}

bool ui_overlay_previewable(const UiNode *node)
{
    return ui_overlay_kind(node->kind) &&
           (node->kind != UI_TOOLTIP || (node->parent && ui_tooltip(node->parent) == node)) &&
           ui_overlay_path_visible(node, ui_root(node), true);
}

bool ui_overlay_visible(const UiNode *node, const UiNode *root)
{
    return ui_overlay_open(node) && ui_overlay_path_visible(node, root, false);
}

bool ui_overlay_entry_visible(const UiInteraction *interaction, const UiOverlayEntry *entry, const UiNode *node,
                              const UiNode *root, UiResolve resolve, void *context)
{
    if (!entry->transient) return ui_overlay_visible(node, root);
    return ui_has_popup(node) && ui_focusable(node) && ui_inside_tree(node, root) &&
           ui_focus_allowed(interaction, node, resolve, context);
}

static UiNode *top_modal(const UiInteraction *interaction, const UiNode *root, UiResolve resolve, void *context)
{
    for (size_t i = retained_layer_count(interaction); i > 0; --i) {
        UiNode *node = resolve(context, interaction->overlays[i - 1].node);
        if (ui_overlay_visible(node, root) && ui_overlay_modal(node)) return node;
    }
    return NULL;
}

static UiNode *top_layer(const UiInteraction *interaction, UiResolve resolve, void *context)
{
    size_t count = retained_layer_count(interaction);
    return count ? resolve(context, interaction->overlays[count - 1].node) : NULL;
}

static UiNode *menu_group(const UiNode *menu)
{
    return menu->parent && menu->parent->kind == UI_MENUITEM ? menu->parent->parent : NULL;
}

static UiNode *parent_menu(const UiNode *menu)
{
    UiNode *group = menu_group(menu);
    return group && group->kind == UI_POPUPMENU ? group : NULL;
}

static UiNode *menu_branch(UiNode *menu, const UiNode *ancestor)
{
    if (!menu || menu->kind != UI_POPUPMENU || menu == ancestor) return NULL;
    for (UiNode *parent = parent_menu(menu); parent && parent != ancestor; parent = parent_menu(menu)) menu = parent;
    return menu;
}

bool ui_focus_allowed(const UiInteraction *interaction, const UiNode *node, UiResolve resolve, void *context)
{
    const UiNode *root = resolve(context, interaction->root);
    const UiNode *modal = top_modal(interaction, root, resolve, context);
    if (!modal) return true;
    for (size_t i = retained_layer_count(interaction); i > 0; --i) {
        UiNode *layer = resolve(context, interaction->overlays[i - 1].node);
        if (ui_overlay_visible(layer, root) && ui_inside_tree(node, layer)) return true;
        if (layer == modal) break;
    }
    return false;
}

bool ui_drag_allowed(const UiInteraction *interaction, const UiNode *node, UiResolve resolve, void *context)
{
    const UiNode *root = resolve(context, interaction->drag.root);
    const UiNode *layer = top_layer(interaction, resolve, context);
    if (!root || !ui_overlay_path_visible(node, root, false) || transient_overlay(interaction) ||
        (layer && layer->kind == UI_POPUPMENU) || !ui_focus_allowed(interaction, node, resolve, context)) return false;
    for (const UiNode *parent = node; parent; parent = parent->parent) {
        if (parent->kind == UI_TOOLTIP || (ui_overlay_kind(parent->kind) && !ui_overlay_open(parent))) return false;
        if (parent == root) break;
    }
    return true;
}

bool ui_drag_source_available(const UiInteraction *interaction, const UiNode *node, UiResolve resolve, void *context)
{
    return ui_drag_registered(node, true) && ui_drag_allowed(interaction, node, resolve, context) &&
           (!interaction->drag.has_item || ui_item_enabled(node, interaction->drag.item));
}

static Rect clip_at_ancestors(const UiNode *node, Rect bounds)
{
    for (const UiNode *child = node; child->parent && !ui_overlay_kind(child->kind); child = child->parent)
        bounds = ui_clip_child(child, bounds);
    return bounds;
}

bool ui_drag_drop_point(const UiNode *node, Rect viewport, Vec2 *position, bool supplied)
{
    Rect bounds = clip_at_ancestors(node, ui_intersection(node->bounds, viewport));
    if (!supplied && ui_has_items(node)) {
        const UiCollection *collection = node->node_overrides->collection;
        bounds = ui_child_viewport(node, bounds);
        size_t row = ui_collection_row(collection, collection->active);
        if (row != SIZE_MAX) {
            bounds = ui_intersection(bounds, ui_collection_rect(node, row));
        }
    }
    if (!(bounds.width > 0 && bounds.height > 0)) return false;
    if (!supplied) *position = (Vec2){bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
    return ui_contains_point(bounds, *position);
}

static const char *scroll_drag_target(UiDrag *drag, UiNode *target, const UiInputFrame *input)
{
    uint64_t previous = drag->pointer_time;
    drag->pointer_time = input->now;
    drag->scrolled = false;
    if (!input->pointer_down || input->pointer_released || !previous || input->now <= previous) return NULL;
    while (target && !ui_has_items(target) && !ui_scroll_viewport(target->kind)) target = target->parent;
    if (!target) return NULL;
    Rect content = ui_content_bounds(target);
    Rect visible = clip_at_ancestors(target, ui_intersection(content, input->viewport));
    if (!ui_contains_point(visible, input->pointer)) return NULL;
    double edge = fmin(26, visible.height * 0.25);
    if (!(edge > 0)) return NULL;
    double y = input->pointer.y - visible.y;
    double speed = fmax(0, (y - visible.height + edge) / edge) - fmax(0, (edge - y) / edge);
    double elapsed = fmin(0.05, (double)(input->now - previous) * 1e-9);
    double scroll = fmax(0, fmin(ui_scroll_limit(target).y, target->scroll.y + speed * 550 * elapsed));
    if (scroll == target->scroll.y) return NULL;
    drag->scrolled = true;
    return ui_set_scroll(target, (Vec2){target->scroll.x, scroll});
}

const char *ui_drag_notice(UiNode *node, UiEvent event, bool success, UiNotices *notices)
{
    return notice(node, event, event == UI_EVENT_DRAG_ENDED ? value_bool(success) : (Value){0}, notices);
}

Rect ui_tooltip_anchor(const UiNode *owner, const Rect *viewport)
{
    Rect clipped = clip_at_ancestors(owner, owner->bounds);
    return viewport ? ui_intersection(clipped, *viewport) : clipped;
}

UiNode *ui_shown_tooltip(const UiInteraction *interaction, const UiNode *root, UiResolve resolve, void *context)
{
    if (!interaction->tooltip.shown || !interaction->pointer_present || interaction->pointer_outside || transient_overlay(interaction) ||
        !object_handle_equal(interaction->root, root->handle)) return NULL;
    UiNode *tip = resolve(context, interaction->tooltip.node);
    if (!tip || !tip->parent || ui_tooltip(tip->parent) != tip || !ui_overlay_path_visible(tip, root, false) ||
        !ui_focus_allowed(interaction, tip->parent, resolve, context)) return NULL;
    return ui_contains_point(ui_tooltip_anchor(tip->parent, NULL), interaction->pointer) ? tip : NULL;
}

static void clear_tooltip(UiInteraction *interaction)
{
    interaction->tooltip.node = (ObjectHandle){0};
    interaction->tooltip.shown = false;
}

static void reset_pointer_capture(UiInteraction *interaction)
{
    interaction->hovered = interaction->pressed = interaction->overlay_pointer = (ObjectHandle){0};
    interaction->overlay_capture = (UiOverlayCapture){0};
    close_transient(interaction);
    clear_tooltip(interaction);
}

typedef enum { UI_CLOSE_STACK, UI_CLOSE_BRANCH, UI_CLOSE_INVALID } UiOverlayRemoval;

static UiNode *layer_focus(const UiOverlayEntry *entry, UiNode *layer, UiResolve resolve, void *context)
{
    UiNode *focus = resolve(context, entry->last_focus);
    if (ui_focusable(focus) && ui_inside_tree(focus, layer)) return focus;
    focus = next_focus(layer, NULL, false);
    return focus ? focus : layer;
}

static const char *close_layers(UiInteraction *interaction, size_t cut, UiOverlayRemoval removal, UiNode *root,
                                UiResolve resolve, void *context, UiNotices *notices)
{
    UiNode *closed = resolve(context, interaction->overlays[cut].node);
    const char *failure = NULL;
    for (size_t i = interaction->overlay_count; i > cut; --i) {
        UiOverlayEntry *entry = &interaction->overlays[i - 1];
        UiNode *layer = resolve(context, entry->node);
        if (removal == UI_CLOSE_BRANCH && i - 1 != cut && !ui_inside_tree(layer, closed)) continue;
        if (removal == UI_CLOSE_INVALID && ui_overlay_entry_visible(interaction, entry, layer, root, resolve, context)) continue;
        if (entry->transient) interaction->color_capture = 0;
        if (ui_overlay_open(layer)) {
            layer->node_overrides->overlay_open = false;
            if (!failure) failure = ui_emit_value(layer, UI_EVENT_CHANGED, notices);
        }
        if (removal != UI_CLOSE_STACK) {
            for (size_t j = 0; j < interaction->overlay_count; ++j) {
                UiOverlayEntry *remaining = &interaction->overlays[j];
                if (object_handle_equal(remaining->restore_layer, entry->node)) {
                    remaining->restore_layer = entry->restore_layer;
                    remaining->restore_focus = entry->restore_focus;
                }
            }
        }
        entry->node = (ObjectHandle){0};
    }
    UiNode *restore = resolve(context, interaction->overlays[cut].restore_focus);
    size_t retained = cut;
    for (size_t i = cut; i < interaction->overlay_count; ++i) {
        if (interaction->overlays[i].node.generation) interaction->overlays[retained++] = interaction->overlays[i];
    }
    interaction->overlay_count = retained;
    if (removal == UI_CLOSE_STACK) {
        reset_pointer_capture(interaction);
    } else {
        UiNode *capture = resolve(context, interaction->overlay_capture.node);
        if (!ui_overlay_visible(capture, root)) interaction->overlay_capture = (UiOverlayCapture){0};
        if (!ui_overlay_visible(resolve(context, interaction->overlay_pointer), root)) interaction->overlay_pointer = (ObjectHandle){0};
        if (!ui_focusable(resolve(context, interaction->pressed))) interaction->pressed = (ObjectHandle){0};
        const UiOverlayEntry *transient = transient_overlay(interaction);
        if (transient && !ui_overlay_entry_visible(interaction, transient, resolve(context, transient->node),
                                                   root, resolve, context)) {
            close_transient(interaction);
        }
        UiNode *focus = resolve(context, interaction->focused);
        if (ui_focusable(focus) && ui_inside_tree(focus, root) && ui_focus_allowed(interaction, focus, resolve, context))
            return failure;
    }
    bool can_restore = ui_focusable(restore) && ui_inside_tree(restore, root) && ui_focus_allowed(interaction, restore, resolve, context);
    size_t layers = retained_layer_count(interaction);
    if (layers) {
        const UiOverlayEntry *top = &interaction->overlays[layers - 1];
        UiNode *layer = resolve(context, top->node);
        bool prefer_window = removal == UI_CLOSE_BRANCH && closed && closed->kind == UI_WINDOW && !ui_inside_tree(restore, layer);
        if (ui_overlay_visible(layer, root) && (!can_restore || prefer_window)) {
            restore = layer_focus(top, layer, resolve, context);
            can_restore = true;
        }
    }
    if (!can_restore) restore = NULL;
    const char *focus_error = ui_change_focus(interaction, restore, resolve, context, notices);
    if (!focus_error) ui_reveal_focus(restore);
    return failure ? failure : focus_error;
}

const char *ui_prune_overlays(UiInteraction *interaction, UiNode *root, UiResolve resolve, void *context, UiNotices *notices)
{
    for (size_t i = 0; i < retained_layer_count(interaction); ++i) {
        UiNode *node = resolve(context, interaction->overlays[i].node);
        if (!ui_overlay_visible(node, root)) return close_layers(interaction, i, UI_CLOSE_INVALID, root, resolve, context, notices);
    }
    const UiOverlayEntry *entry = transient_overlay(interaction);
    if (entry && !ui_overlay_entry_visible(interaction, entry, resolve(context, entry->node), root, resolve, context)) {
        close_transient(interaction);
    }
    return NULL;
}

const char *ui_open_overlay(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices)
{
    if (!node || !ui_overlay_kind(node->kind)) return "expected a retained UI overlay";
    if (node->kind == UI_TOOLTIP) return "tooltips open automatically on hover";
    UiNode *root = (UiNode *)ui_root(node);
    UiNode *prior_root = resolve(context, interaction->root);
    if (!ui_focus_allowed(interaction, node, resolve, context) && prior_root != root)
        return "cannot open a popup outside the active modal UI tree";
    const char *failure = ui_prune_overlays(interaction, root, resolve, context, notices);
    if (failure || ui_overlay_open(node)) return failure;
    for (UiNode *item = node; item; item = item->parent) {
        if (!ui_participates(item) || !item->style.enabled || (item->private_child && ui_has_items(item->parent)) ||
            (item != node && ui_overlay_kind(item->kind) && !ui_overlay_open(item)))
            return "a popup requires a visible, enabled UI hierarchy";
    }
    UiNode *modal = top_modal(interaction, root, resolve, context);
    if (modal && !ui_overlay_modal(node) && !ui_inside_tree(node, modal))
        return "nonmodal popups must belong to the active modal";
    bool menu = node->kind == UI_POPUPMENU;
    if (menu) {
        UiNode *other = menu_branch(top_layer(interaction, resolve, context), parent_menu(node));
        if (other) {
            failure = ui_close_overlay(interaction, other, resolve, context, notices);
            if (failure) return failure;
        }
    }
    if (!reserve(&interaction->overlays, &interaction->overlay_capacity, retained_layer_count(interaction) + 1,
                 sizeof *interaction->overlays))
        return "out of memory opening UI overlay";
    bool files = node->kind == UI_FILEDIALOG;
    if (files) {
        failure = ui_refresh_file_dialog(node);
        if (failure) return failure;
    }
    if (menu && node->parent && node->parent->kind == UI_MENUITEM) {
        failure = ui_change_focus(interaction, node->parent, resolve, context, notices);
        if (failure) return failure;
    }
    close_transient(interaction);
    UiOverlayEntry entry = {.node = node->handle, .restore_focus = interaction->focused, .reveal_focus = menu};
    size_t previous_layer = focus_layer(interaction, resolve(context, entry.restore_focus), resolve, context);
    if (previous_layer != SIZE_MAX) entry.restore_layer = interaction->overlays[previous_layer].node;
    interaction->overlays[interaction->overlay_count++] = entry;
    interaction->root = root->handle;
    node->node_overrides->overlay_open = true;
    if (menu) ui_set_scroll(node, (Vec2){0});
    reset_pointer_capture(interaction);
    UiNode *focus = files ? ui_file_dialog_initial_focus(node) : next_focus(node, NULL, false);
    failure = ui_change_focus(interaction, focus ? focus : node, resolve, context, notices);
    return failure ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

const char *ui_close_overlay(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices)
{
    if (!node || !ui_overlay_kind(node->kind)) return "expected a retained UI overlay";
    if (node->kind == UI_TOOLTIP) return "tooltips close automatically";
    UiNode *root = resolve(context, interaction->root);
    bool independent = node->kind == UI_POPUPMENU || (node->kind == UI_WINDOW && !ui_overlay_modal(node));
    UiOverlayRemoval removal = independent ? UI_CLOSE_BRANCH : UI_CLOSE_STACK;
    for (size_t i = 0; i < retained_layer_count(interaction); ++i) {
        if (object_handle_equal(interaction->overlays[i].node, node->handle))
            return close_layers(interaction, i, removal, root, resolve, context, notices);
    }
    return NULL;
}

typedef struct {
    UiNode *node;
    UiNode *tooltip;
    UiNode *drag;
    bool track_tooltip;
    bool find_source;
    bool find_target;
    bool visual;
} UiHit;

static void hit_attachments(UiNode *node, bool inside, UiHit *hit)
{
    if (!inside || !node->node_overrides) return;
    bool tooltip = hit->track_tooltip && !hit->tooltip;
    bool drag = !hit->drag && (hit->find_source || hit->find_target);
    if (tooltip) hit->tooltip = ui_tooltip(node);
    if (drag && ui_drag_registered(node, hit->find_source)) hit->drag = node;
}

static const char *hit_node(UiNode *node, Rect clip, Vec2 point, UiHit *hit)
{
    if (!node->style.visible || (!hit->visual && !node->style.enabled) || !ui_contains_point(clip, point)) return NULL;
    bool inside = ui_contains_point(node->bounds, point);
    if (!inside && !node->child_count) return NULL;
    Rect content = node->style.clip ? ui_intersection(
        ui_titled_overlay(node->kind) ? ui_overlay_body(node) : ui_content_bounds(node), clip) : clip;
    bool page_panel = ui_has_header(node->kind);
    if (page_panel) {
        if (ui_contains_point(content, point)) {
            size_t index = ui_header_at(node, point);
            if (index != SIZE_MAX) {
                if (!hit->visual) ui_pages(node)->hovered = index;
                hit->node = node;
                hit_attachments(node, inside, hit);
                return NULL;
            }
        }
        if (node->style.clip) content = ui_intersection(ui_page_body(node), content);
        if (node->kind == UI_TABPANEL) {
            UiNode *active = ui_pages(node)->active;
            const char *failure = active ? hit_node(active, content, point, hit) : NULL;
            if (hit->visual && !hit->node && inside) hit->node = node;
            hit_attachments(node, inside, hit);
            return failure;
        }
        if (!ui_expanded(node)) {
            if (hit->visual && inside) hit->node = node;
            hit_attachments(node, inside, hit);
            return NULL;
        }
    }
    bool split = ui_split_kind(node->kind);
    bool divider = split && node->visible_children == 2;
    if (divider && ui_contains_point(content, point) && ui_contains_point(ui_split_divider(node), point)) {
        hit->node = node;
        hit_attachments(node, inside, hit);
        return NULL;
    }
    const char *failure = NULL;
    size_t remaining = ui_contains_point(content, point) ? ui_paint_child_count(node) : 0;
    if (remaining) {
        if (!ui_paint_order(node)) return "out of memory ordering UI hit targets";
        bool layers_around_parent = ui_paints_over_negative_children(node);
        for (; remaining && !hit->node && !failure; --remaining) {
            UiNode *child = node->paint[remaining - 1].node;
            if (layers_around_parent && child->style.layer < 0) break;
            if (ui_in_flow(child)) failure = hit_node(child, content, point, hit);
        }
    }
    if (!failure && !hit->node && hit->visual && ui_has_items(node)) {
        UiNode *item = ui_visible_item_row(node, NULL, &point, NULL);
        if (item) failure = hit_node(item, ui_clip_child(item, clip), point, hit);
    }
    if (!failure && !hit->node && inside &&
        (hit->visual || (!split && !page_panel && ui_can_focus(node)) || node->kind == UI_SCROLL || node->kind == UI_LISTVIEW)) {
        hit->node = node;
    }
    for (; remaining && !hit->node && !failure; --remaining) {
        UiNode *child = node->paint[remaining - 1].node;
        if (ui_in_flow(child)) failure = hit_node(child, content, point, hit);
    }
    hit_attachments(node, inside, hit);
    return failure;
}

const char *ui_pick(const UiInteraction *interaction, UiNode *root, UiNode *sample, Vec2 point, Rect viewport,
                    UiResolve resolve, void *context, UiNode **result)
{
    *result = NULL;
    if (!ui_contains_point(viewport, point)) return NULL;
    UiNode *layer = root;
    if (sample) {
        for (UiNode *overlay = sample; overlay; overlay = overlay->parent) {
            if (!ui_overlay_kind(overlay->kind)) continue;
            if (overlay->kind == UI_TOOLTIP) {
                Rect anchor = ui_tooltip_anchor(overlay->parent, &viewport);
                if (anchor.width <= 0 || anchor.height <= 0) continue;
            }
            if (ui_contains_point(overlay->bounds, point)) {
                layer = overlay;
                break;
            }
            if (ui_overlay_modal(overlay) || overlay->kind == UI_POPUPMENU) return NULL;
        }
    } else if (object_handle_equal(interaction->root, root->handle)) {
        const UiOverlayEntry *popup = transient_overlay(interaction);
        if (popup && ui_overlay_entry_visible(interaction, popup, resolve(context, popup->node), root, resolve, context))
            return NULL;
        for (size_t i = retained_layer_count(interaction); i > 0; --i) {
            UiNode *overlay = resolve(context, interaction->overlays[i - 1].node);
            if (!ui_overlay_visible(overlay, root)) continue;
            if (ui_contains_point(overlay->bounds, point)) {
                layer = overlay;
                break;
            }
            if (ui_overlay_modal(overlay) || overlay->kind == UI_POPUPMENU) return NULL;
        }
    }
    if (layer == root) viewport = ui_intersection(viewport, root->bounds);
    UiHit hit = {.visual = true};
    const char *failure = hit_node(layer, viewport, point, &hit);
    if (!failure) *result = hit.node;
    return failure;
}

void ui_reveal_focus(const UiNode *node)
{
    if (!node || ui_overlay_kind(node->kind) || node->bounds.width <= 0 || node->bounds.height <= 0) {
        return;
    }
    Rect area = node->bounds;
    for (UiNode *parent = node->parent; parent; parent = parent->parent) {
        if (ui_scroll_viewport(parent->kind) || ui_is_collection_kind(parent->kind)) {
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
        if (ui_overlay_kind(parent->kind)) break;
    }
}

static double range_pointer_value(UiRangeGeometry geometry, UiRange range, Vec2 pointer, double grab)
{
    if (geometry.travel <= 0) return range.value;
    double center = (geometry.horizontal ? geometry.thumb.width : geometry.thumb.height) * 0.5;
    double point = geometry.horizontal ? pointer.x - geometry.track.x : pointer.y - geometry.track.y;
    double fraction = (point - center - grab) / geometry.travel;
    if (geometry.reverse) fraction = 1 - fraction;
    return range.minimum + fraction * (range.maximum - range.minimum);
}

static const char *step_range_value(UiNode *node, int direction, UiNotices *notices)
{
    UiRange range = node->range;
    double increment = range.step > 0 ? range.step : (range.maximum - range.minimum) / 20;
    return set_range_value(node, range.value + direction * increment, notices);
}

static int range_button_direction(UiPart part)
{
    return (part == UI_PART_INCREMENT) - (part == UI_PART_DECREMENT);
}

static const char *picker_value(UiNode *node, unsigned channel, double value, UiNotices *notices)
{
    uint32_t color = ui_color(node);
    const char *failure = ui_picker_set_component(node, channel, value);
    return failure || color == ui_color(node) ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

bool ui_picker_editing(const UiNode *node)
{
    return node && ui_color_kind(node->kind) && node->node_overrides && node->node_overrides->color_picker &&
           node->node_overrides->color_picker->entry_field;
}

Text ui_picker_selection(const UiNode *node)
{
    if (!ui_picker_editing(node)) return (Text){0};
    const UiColorPicker *picker = node->node_overrides->color_picker;
    size_t first = picker->entry_anchor < picker->entry_caret ? picker->entry_anchor : picker->entry_caret;
    size_t last = picker->entry_anchor > picker->entry_caret ? picker->entry_anchor : picker->entry_caret;
    return (Text){picker->entry + first, last - first};
}

Rect ui_picker_editing_area(UiNode *node, Rect viewport, double *caret)
{
    UiColorPicker *picker = node->node_overrides->color_picker;
    Rect bounds = node->kind == UI_COLORPICKERBUTTON ? ui_picker_popup_bounds(node, viewport) : node->bounds;
    Rect area = ui_picker_geometry(node, bounds).fields[picker->entry_field - 1];
    double prefix = picker->entry_field == UI_PICKER_HEX || picker->shared_mode ? 3 : 18;
    *caret = prefix;
    if (!ui_picker_entry_layout(picker)) *caret += ui_picker_entry_position(picker, picker->entry_caret);
    return area;
}

static void picker_begin_entry(UiNode *node, unsigned field)
{
    UiColorPicker *picker = node->node_overrides->color_picker;
    ui_picker_clear_entry(node);
    picker->entry_field = field;
    if (field != UI_PICKER_HEX) picker->active = field - 1;
    int length = field == UI_PICKER_HEX ? snprintf(picker->entry, sizeof picker->entry, "#%08X", picker->color) :
        ui_picker_format(node, field - 1, picker->entry, sizeof picker->entry);
    picker->entry_length = picker->entry_caret = (size_t)length;
    picker->entry_anchor = 0;
}

static int picker_digit(char digit, bool hex)
{
    if (digit >= '0' && digit <= '9') return digit - '0';
    if (hex && digit >= 'a' && digit <= 'f') return digit - 'a' + 10;
    if (hex && digit >= 'A' && digit <= 'F') return digit - 'A' + 10;
    return -1;
}

static bool picker_parse_entry(const UiNode *node, const UiColorPicker *picker, double *value)
{
    bool hex = picker->entry_field == UI_PICKER_HEX;
    size_t first = hex && picker->entry_length && picker->entry[0] == '#' ? 1 : 0;
    size_t length = picker->entry_length - first;
    if (!length || (hex && length != 6 && length != 8)) return false;
    if (!hex) {
        double result = 0, fraction = 0;
        bool decimal = false, digits = false;
        for (size_t i = 0; i < picker->entry_length; ++i) {
            char c = picker->entry[i];
            if (c == '.' && !decimal && ui_picker_mode(node) != UI_PICKER_RGBA255) {
                decimal = true;
                fraction = 1;
                continue;
            }
            int digit = picker_digit(c, false);
            if (digit < 0) return false;
            digits = true;
            if (decimal) {
                fraction *= 0.1;
                result += digit * fraction;
            } else result = result * 10 + digit;
        }
        if (!digits || result > ui_picker_maximum(node, picker->entry_field - 1)) return false;
        *value = result;
        return true;
    }
    uint32_t result = 0;
    for (size_t i = first; i < picker->entry_length; ++i) {
        int digit = picker_digit(picker->entry[i], hex);
        if (digit < 0) return false;
        result = result * 16u + (unsigned)digit;
    }
    *value = length == 6 ? (result << 8) | 255u : result;
    return true;
}

static const char *picker_finish_entry(UiNode *node, bool keep_invalid, UiNotices *notices)
{
    if (!ui_picker_editing(node)) return NULL;
    UiColorPicker *picker = node->node_overrides->color_picker;
    unsigned field = picker->entry_field;
    double value;
    if (!picker_parse_entry(node, picker, &value)) {
        if (keep_invalid) picker->entry_invalid = true;
        else ui_picker_clear_entry(node);
        return NULL;
    }
    if (field != UI_PICKER_HEX) {
        char original[16];
        int length = ui_picker_format(node, field - 1, original, sizeof original);
        if (text_equal((Text){picker->entry, picker->entry_length}, (Text){original, (size_t)length})) {
            ui_picker_clear_entry(node);
            return NULL;
        }
    }
    ui_picker_clear_entry(node);
    if (field != UI_PICKER_HEX) return picker_value(node, field - 1, value, notices);
    if (picker->color == (uint32_t)value) return NULL;
    const char *failure = ui_set_color(node, (uint32_t)value);
    return failure ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

static void picker_replace_entry(UiColorPicker *picker, size_t first, size_t last, Text text)
{
    bool hex = picker->entry_field == UI_PICKER_HEX;
    bool decimal = !hex && picker->shared_mode && *picker->shared_mode != UI_PICKER_RGBA255;
    size_t retained = picker->entry_length - (last - first);
    if (text.length > (hex ? 9u : decimal ? sizeof picker->entry - 1 : 3u) - retained) {
        picker->entry_invalid = true;
        return;
    }
    size_t length = retained + text.length;
    for (size_t i = 0; i < text.length; ++i) {
        if (picker_digit(text.data[i], hex) < 0 && !(hex && text.data[i] == '#' && first + i == 0) &&
            !(decimal && text.data[i] == '.')) {
            picker->entry_invalid = true;
            return;
        }
    }
    memmove(picker->entry + first + text.length, picker->entry + last, picker->entry_length - last);
    if (text.length) memcpy(picker->entry + first, text.data, text.length);
    picker->entry[length] = '\0';
    picker->entry_length = length;
    picker->entry_anchor = picker->entry_caret = first + text.length;
    picker->entry_invalid = false;
    ui_picker_invalidate_entry(picker);
}

const char *ui_apply_picker_edit(UiNode *node, const UiEditInput *input, UiNotices *notices, bool *consumed)
{
    if (!ui_picker_editing(node)) return NULL;
    *consumed = true;
    UiColorPicker *picker = node->node_overrides->color_picker;
    if (input->cancel) {
        ui_picker_clear_entry(node);
        return NULL;
    }
    if (input->submit || input->activate) return picker_finish_entry(node, true, notices);
    if (input->select_all) {
        picker->entry_anchor = 0;
        picker->entry_caret = picker->entry_length;
        return NULL;
    }
    size_t start = picker->entry_anchor < picker->entry_caret ? picker->entry_anchor : picker->entry_caret;
    size_t end = picker->entry_anchor > picker->entry_caret ? picker->entry_anchor : picker->entry_caret;
    if (input->home || input->end || input->left || input->right) {
        size_t caret = picker->entry_caret;
        if (input->home) caret = 0;
        else if (input->end) caret = picker->entry_length;
        else if (!input->shift && start != end) caret = input->left ? start : end;
        else if (input->left && caret) --caret;
        else if (input->right && caret < picker->entry_length) ++caret;
        picker->entry_caret = caret;
        if (!input->shift) picker->entry_anchor = caret;
    } else if (input->backspace || input->delete_key || input->cut || input->text.length) {
        if (start == end && input->backspace && start) --start;
        if (start == end && input->delete_key && end < picker->entry_length) ++end;
        picker_replace_entry(picker, start, end, input->text);
    }
    return NULL;
}

static bool pointer_in_bounds(const UiInputFrame *input, Rect bounds)
{
    return input->pointer_present && !input->pointer_outside && ui_contains_point(bounds, input->pointer);
}

static const char *picker_pointer(UiInteraction *interaction, UiNode *node, Rect bounds, const UiInputFrame *input,
                                  UiNotices *notices)
{
    ui_picker_sync_mode(node);
    UiPickerGeometry layout = ui_picker_geometry(node, bounds);
    if (input->pointer_canceled) ui_picker_clear_entry(node);
    if (input->pointer_pressed) {
        interaction->color_capture = 0;
        if (ui_picker_has_modes(node)) {
            for (unsigned i = 0; i < UI_PICKER_MODE_COUNT; ++i) {
                if (pointer_in_bounds(input, layout.modes[i])) {
                    ui_picker_clear_entry(node);
                    ui_picker_select_mode(node, (UiPickerMode)i);
                    return NULL;
                }
            }
        }
        unsigned field = 0;
        for (unsigned i = 1; i <= UI_PICKER_HEX; ++i) {
            if (pointer_in_bounds(input, layout.fields[i - 1])) {
                field = i;
                break;
            }
        }
        UiColorPicker *picker = node->node_overrides->color_picker;
        if (field && field == picker->entry_field) {
            const char *failure = ui_picker_entry_layout(picker);
            if (failure) return failure;
            Rect box = layout.fields[field - 1];
            double x = input->pointer.x - box.x - (field == UI_PICKER_HEX || picker->shared_mode ? 4 : 18);
            double distance = INFINITY;
            for (size_t i = 0; i < picker->entry_carets.count; ++i) {
                const TextCaretStop *stop = &picker->entry_carets.stops[i];
                double next = fabs(x - stop->position.x);
                if (next >= distance) continue;
                distance = next;
                picker->entry_anchor = picker->entry_caret = stop->offset;
            }
            return NULL;
        }
        const char *failure = picker_finish_entry(node, false, notices);
        if (failure) return failure;
        if (field) {
            picker_begin_entry(node, field);
            return NULL;
        }
        for (unsigned i = 0; i < UI_COLOR_CHANNELS; ++i) {
            Rect row = layout.rows[i];
            if (!pointer_in_bounds(input, row)) continue;
            node->node_overrides->color_picker->active = i;
            if (ui_contains_point(layout.tracks[i], input->pointer)) interaction->color_capture = i + 1;
            break;
        }
    }
    unsigned capture = interaction->color_capture;
    if (input->pointer_canceled || input->pointer_released || !input->pointer_down) interaction->color_capture = 0;
    if (!capture || !input->pointer_present || input->pointer_canceled ||
        !(input->pointer_pressed || input->pointer_down || input->pointer_released)) return NULL;
    unsigned channel = capture - 1;
    Rect area = layout.tracks[channel];
    UiRange range = {.maximum = ui_picker_maximum(node, channel), .value = ui_picker_component(node, channel)};
    UiRangeGeometry geometry = ui_range_box(area, range, (UiRangeStyle){0}, UI_SLIDER);
    if (input->pointer_pressed) interaction->range_capture = ui_range_part_at(&geometry, input->pointer);
    return picker_value(node, channel, range_pointer_value(geometry, range, input->pointer, 0), notices);
}

static const char *picker_keys(UiNode *node, const UiInputFrame *input, UiNotices *notices)
{
    ui_picker_sync_mode(node);
    UiColorPicker *picker = node->node_overrides->color_picker;
    if (input->up || input->down) {
        unsigned direction = input->up ? UI_COLOR_CHANNELS - 1 : 1;
        picker->active = (picker->active + direction) % UI_COLOR_CHANNELS;
    }
    unsigned channel = picker->active;
    if (!(input->left || input->right || input->home || input->end)) return NULL;
    double value = ui_picker_component(node, channel);
    double step = ui_picker_mode(node) == UI_PICKER_RGBA1 ? 1.0 / 255 : 1;
    if (input->left) value -= step;
    if (input->right) value += step;
    if (input->home) value = 0;
    if (input->end) value = ui_picker_maximum(node, channel);
    return picker_value(node, channel, value, notices);
}

static UiNode *available_submenu(const UiNode *item)
{
    UiNode *submenu = ui_submenu(item);
    return submenu && ui_participates(submenu) && submenu->style.enabled ? submenu : NULL;
}

const char *ui_trigger(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context, UiNotices *notices)
{
    if (!ui_focusable(node)) return NULL;
    UiNode *file_dialog = node->kind == UI_FILEDIALOG ? node : ui_file_dialog_owner(node);
    if (file_dialog) {
        bool close;
        const char *failure = ui_file_dialog_action(file_dialog, node, &close);
        if (failure || !close) return failure;
        if (ui_file_dialog_result(file_dialog).length) failure = ui_emit_value(file_dialog, UI_EVENT_SUBMITTED, notices);
        const char *close_error = ui_close_overlay(interaction, file_dialog, resolve, context, notices);
        return failure ? failure : close_error;
    }
    if (node->kind == UI_MENUITEM) {
        UiNode *submenu = ui_submenu(node);
        if (ui_overlay_open(submenu)) return ui_close_overlay(interaction, submenu, resolve, context, notices);
        if (submenu) return available_submenu(node) ?
            ui_open_overlay(interaction, submenu, resolve, context, notices) : NULL;
        const char *failure = ui_activate(node, notices);
        if (failure || !node->parent || node->parent->kind != UI_POPUPMENU) return failure;
        return ui_close_overlay(interaction, menu_branch(node->parent, NULL), resolve, context, notices);
    }
    if (!ui_has_popup(node)) return ui_activate(node, notices);
    UiNode *root = (UiNode *)ui_root(node);
    if (!object_handle_equal(interaction->root, root->handle)) {
        const char *failure = ui_prune_overlays(interaction, root, resolve, context, notices);
        if (failure) return failure;
        reset_pointer_capture(interaction);
        interaction->root = root->handle;
    }
    clear_tooltip(interaction);
    const UiOverlayEntry *current = transient_overlay(interaction);
    bool was_open = current && object_handle_equal(current->node, node->handle);
    if (current) {
        const char *failure = picker_finish_entry(resolve(context, current->node), false, notices);
        if (failure) return failure;
    }
    close_transient(interaction);
    if (was_open) return NULL;
    if (!reserve(&interaction->overlays, &interaction->overlay_capacity, interaction->overlay_count + 1,
                 sizeof *interaction->overlays)) return "out of memory opening UI overlay";
    interaction->overlays[interaction->overlay_count++] = (UiOverlayEntry){.node = node->handle, .transient = true};
    interaction->hovered = interaction->pressed = interaction->overlay_pointer = (ObjectHandle){0};
    size_t active = node->kind == UI_OPTIONBUTTON ? (size_t)ui_selected(node) : 0;
    interaction->choices = (UiChoicePopup){.first = active, .active = active, .pressed = SIZE_MAX};
    return NULL;
}

static const char *choice_input(UiInteraction *interaction, UiNode *node, const UiInputFrame *input,
                                UiNotices *notices)
{
    UiChoiceGeometry geometry = ui_choice_geometry(node, input->viewport);
    UiChoicePopup *choices = &interaction->choices;
    size_t limit = node->choice_count - geometry.count;
    if (choices->first > limit) choices->first = limit;
    if (choices->active >= node->choice_count) choices->active = 0;
    if (input->up || input->down) {
        choices->active = input->up ? (choices->active + node->choice_count - 1) % node->choice_count :
                                     (choices->active + 1) % node->choice_count;
        if (choices->active < choices->first) choices->first = choices->active;
        if (geometry.count && choices->active >= choices->first + geometry.count)
            choices->first = choices->active - geometry.count + 1;
    }
    size_t row = input->pointer_present && !input->pointer_outside ?
                 ui_choice_row(&geometry, input->pointer) : SIZE_MAX;
    if (row != SIZE_MAX && input->wheel.y != 0) {
        double offset = fmin(3, ceil(fabs(input->wheel.y)));
        choices->first = (size_t)fmax(0, fmin((double)limit, (double)choices->first + (input->wheel.y > 0 ? -offset : offset)));
        if (choices->active < choices->first) choices->active = choices->first;
        if (choices->active >= choices->first + geometry.count) choices->active = choices->first + geometry.count - 1;
        choices->pressed = SIZE_MAX;
    }
    size_t hovered = row == SIZE_MAX ? SIZE_MAX : choices->first + row;
    if (input->pointer_pressed) {
        choices->pressed = hovered;
        if (choices->pressed == SIZE_MAX) close_transient(interaction);
    }
    size_t chosen = SIZE_MAX;
    if (input->pointer_released) {
        if (choices->pressed == hovered) chosen = choices->pressed;
        choices->pressed = SIZE_MAX;
    }
    if (input->activate) chosen = choices->active;
    if (chosen >= node->choice_count) return NULL;
    close_transient(interaction);
    if (node->kind == UI_OPTIONBUTTON && (int64_t)chosen == ui_selected(node)) return NULL;
    const char *failure = ui_select(node, (int64_t)chosen);
    return failure ? failure : ui_emit_value(node, UI_EVENT_CHANGED, notices);
}

static const char *popup_input(UiInteraction *interaction, UiNode *node, const UiInputFrame *input,
                               UiNotices *notices, bool *consumed)
{
    bool picker = node->kind == UI_COLORPICKERBUTTON;
    bool tab = input->next || input->previous;
    *consumed = !tab && (input->pointer_pressed || input->pointer_down || input->pointer_released ||
                input->pointer_canceled || input->wheel.x != 0 || input->wheel.y != 0 ||
                input->up || input->down || input->left || input->right || input->activate || input->cancel ||
                (picker && (input->home || input->end)));
    bool editing = picker && ui_picker_editing(node);
    if (tab || input->cancel || input->pointer_canceled || (picker && input->activate)) {
        if (editing) {
            if (input->cancel || input->pointer_canceled) ui_picker_clear_entry(node);
            else {
                const char *failure = picker_finish_entry(node, false, notices);
                if (failure) return failure;
            }
        }
        close_transient(interaction);
        return NULL;
    }
    if (!picker) return choice_input(interaction, node, input, notices);
    Rect bounds = ui_picker_popup_bounds(node, input->viewport);
    if (input->pointer_pressed && !pointer_in_bounds(input, bounds)) {
        const char *failure = picker_finish_entry(node, false, notices);
        if (failure) return failure;
        close_transient(interaction);
        return NULL;
    }
    const char *failure = picker_pointer(interaction, node, bounds, input, notices);
    if (!failure && !ui_picker_editing(node) && (input->up || input->down || input->left || input->right || input->home || input->end))
        failure = picker_keys(node, input, notices);
    return failure;
}

static const char *pointer_hit(UiNode *root, const UiInputFrame *input, UiHit *hit)
{
    bool available = root && ui_participates(root) && (!ui_overlay_kind(root->kind) || ui_overlay_open(root));
    return available && input->pointer_present && !input->pointer_outside
        ? hit_node(root, input->viewport, input->pointer, hit) : NULL;
}

static const char *pointer_input(UiInteraction *interaction, UiNode *root, UiNode *hit, const UiInputFrame *input,
                                 UiResolve resolve, void *context, UiNotices *notices, bool *consumed)
{
    const char *failure = NULL;
    interaction->hovered = hit ? hit->handle : (ObjectHandle){0};
    if (ui_has_items(hit)) hit->node_overrides->collection->hovered = ui_collection_at(hit, input->pointer);
    if (hit && (input->wheel.x != 0 || input->wheel.y != 0)) {
        for (UiNode *target = hit; target; target = target->parent) {
            if (ui_scroll_viewport(target->kind) || ui_is_collection_kind(target->kind)) {
                Vec2 offset = {fmax(0, target->scroll.x - input->wheel.x * 32),
                               fmax(0, target->scroll.y - input->wheel.y * 32)};
                *consumed = true;
                return ui_set_scroll(target, offset);
            }
            if (target == root) break;
        }
    }
    if (input->pointer_pressed) {
        UiNode *focus = ui_focusable(hit) ? hit : NULL;
        interaction->preserve_focus_selection = focus && focus->select_on_focus &&
            !object_handle_equal(interaction->focused, focus->handle);
        if (focus && focus->kind == UI_TABPANEL) {
            const UiPageLayout *pages = ui_pages(focus);
            if (pages->hovered < pages->count && !focus->children[pages->headers[pages->hovered].child_index]->style.enabled) {
                *consumed = true;
                return NULL;
            }
        }
        if (focus || !ui_overlay_open(root) || !ui_contains_point(root->bounds, input->pointer))
            failure = ui_change_focus(interaction, focus, resolve, context, notices);
        else if (root->kind == UI_WINDOW && !ui_inside_tree(resolve(context, interaction->focused), root)) {
            size_t layer = focus_layer(interaction, root, resolve, context);
            if (layer != SIZE_MAX)
                failure = ui_change_focus(interaction, layer_focus(&interaction->overlays[layer], root, resolve, context),
                                          resolve, context, notices);
        }
        interaction->pressed = focus ? focus->handle : (ObjectHandle){0};
        interaction->pressed_tab = (ObjectHandle){0};
        interaction->pointer_grab = 0;
        interaction->color_capture = 0;
        interaction->range_capture = UI_PART_COUNT;
        interaction->pressed_item = -1;
        interaction->pressed_item_marker = false;
        if (ui_has_items(focus)) {
            UiCollection *collection = focus->node_overrides->collection;
            size_t index = collection->hovered;
            if (index < collection->count && !collection->items[index].disabled) {
                collection->active = index;
                interaction->pressed_item = collection->items[index].id;
                interaction->pressed_item_marker = ui_tree_hit_marker(focus, index, input->pointer);
            }
        }
        *consumed |= focus != NULL;
        if (!failure && focus && focus->kind == UI_SPINBOX &&
            ui_contains_point(ui_spin_button(focus, input->pointer.y < focus->bounds.y + focus->bounds.height * 0.5), input->pointer)) {
            int direction = input->pointer.y < focus->bounds.y + focus->bounds.height * 0.5 ? 1 : -1;
            failure = spin_step(focus, direction, notices);
            interaction->range_capture = direction > 0 ? UI_PART_INCREMENT : UI_PART_DECREMENT;
        } else if (ui_editable(focus) && !interaction->preserve_focus_selection) {
            Vec2 origin = ui_text_origin(focus);
            pick_caret(focus, (Vec2){input->pointer.x - origin.x, input->pointer.y - origin.y});
            focus->selection = focus->caret;
            if (focus->editor) focus->editor->anchor_index = focus->editor->caret_index;
            ui_clear_composition(focus);
        } else if (focus && ui_is_split(focus)) {
            Rect gap = ui_split_divider(focus);
            interaction->pointer_grab = ui_split_horizontal(focus) ? input->pointer.x - gap.x - gap.width * 0.5 :
                                                                     input->pointer.y - gap.y - gap.height * 0.5;
        } else if (focus && (ui_slider_kind(focus->kind) || ui_scrollbar_kind(focus->kind))) {
            UiRangeGeometry geometry = ui_range_geometry(focus);
            UiPart part = ui_range_part_at(&geometry, input->pointer);
            Rect thumb = geometry.thumb;
            interaction->range_capture = part;
            if (ui_scrollbar_kind(focus->kind) && part == UI_PART_THUMB) {
                interaction->pointer_grab = geometry.horizontal ? input->pointer.x - thumb.x - thumb.width * 0.5 :
                                                                  input->pointer.y - thumb.y - thumb.height * 0.5;
            }
            int direction = range_button_direction(part);
            if (!failure && direction) failure = step_range_value(focus, direction, notices);
        } else if (focus && focus->kind == UI_TABPANEL) {
            const UiPageLayout *pages = ui_pages(focus);
            if (pages->hovered < pages->count)
                interaction->pressed_tab = focus->children[pages->headers[pages->hovered].child_index]->handle;
        }
    }
    UiNode *pressed = resolve(context, interaction->pressed);
    if (!ui_focusable(pressed) || !ui_inside_tree(pressed, root)) {
        interaction->pressed = (ObjectHandle){0};
    } else if (!failure) {
        if (pressed->kind == UI_COLORPICKER) {
            if (input->pointer_down || input->pointer_released || input->pointer_canceled) *consumed = true;
            failure = picker_pointer(interaction, pressed, pressed->bounds, input, notices);
        } else if (pressed->kind == UI_SPINBOX && range_button_direction(interaction->range_capture)) {
            *consumed |= input->pointer_down || input->pointer_released || input->pointer_canceled;
        } else if (ui_editable(pressed) && !interaction->preserve_focus_selection && !input->pointer_canceled && input->pointer_present &&
                   (input->pointer_down || input->pointer_released) && !input->pointer_pressed) {
            Vec2 origin = ui_text_origin(pressed);
            pick_caret(pressed, (Vec2){input->pointer.x - origin.x, input->pointer.y - origin.y});
            *consumed = true;
        } else if (ui_is_split(pressed) && !input->pointer_canceled && input->pointer_present &&
            (input->pointer_down || input->pointer_released) && !input->pointer_pressed) {
            Rect content = ui_content_bounds(pressed), gap = ui_split_divider(pressed);
            bool horizontal = ui_split_horizontal(pressed);
            double gap_size = horizontal ? gap.width : gap.height;
            double travel = (horizontal ? content.width : content.height) - gap_size;
            double pointer = horizontal ? input->pointer.x - content.x : input->pointer.y - content.y;
            if (travel > 0) {
                double fraction = (pointer - interaction->pointer_grab - gap_size * 0.5) / travel;
                failure = ui_set_split(pressed, fmax(0, fmin(1, fraction)));
            }
            *consumed = true;
        } else if ((ui_slider_kind(pressed->kind) || ui_scrollbar_kind(pressed->kind)) && !input->pointer_canceled &&
                   input->pointer_present && (input->pointer_down || input->pointer_pressed || input->pointer_released)) {
            if (!range_button_direction(interaction->range_capture)) {
                UiRangeGeometry geometry = ui_range_geometry(pressed);
                if (geometry.travel > 0) {
                    double value = range_pointer_value(geometry, pressed->range, input->pointer, interaction->pointer_grab);
                    failure = set_range_value(pressed, value, notices);
                }
            }
            *consumed = true;
        } else if (!input->pointer_canceled && input->pointer_released && pressed == hit && pressed->kind != UI_SPINBOX) {
            if (ui_has_items(pressed)) {
                UiCollection *collection = pressed->node_overrides->collection;
                size_t index = collection->hovered;
                if (index < collection->count && interaction->pressed_item == collection->items[index].id &&
                    !collection->items[index].disabled) {
                    bool marker = ui_tree_hit_marker(pressed, index, input->pointer);
                    if (marker && interaction->pressed_item_marker) {
                        failure = ui_change_item_expansion(pressed, interaction->pressed_item,
                                                           !collection->tree->links[index].expanded, notices);
                    } else if (!marker && !interaction->pressed_item_marker) {
                        collection->active = index;
                        failure = ui_change_item_selection(pressed, interaction->pressed_item,
                            !collection->multiple || !collection->items[index].selected, notices);
                    }
                }
            } else if (pressed->kind == UI_TABPANEL) {
                const UiPageLayout *pages = ui_pages(pressed);
                if (pages->hovered < pages->count) {
                    size_t child = pages->headers[pages->hovered].child_index;
                    UiNode *tab = pressed->children[child];
                    if (tab->style.enabled && object_handle_equal(tab->handle, interaction->pressed_tab))
                        failure = select_tab(pressed, (int64_t)child, notices);
                }
            } else {
                failure = ui_trigger(interaction, pressed, resolve, context, notices);
            }
            *consumed = true;
        }
    }
    return failure;
}

static size_t overlay_at(const UiInteraction *interaction, const UiInputFrame *input, UiResolve resolve, void *context)
{
    if (!pointer_in_bounds(input, input->viewport)) return SIZE_MAX;
    for (size_t i = retained_layer_count(interaction); i > 0; --i) {
        UiNode *node = resolve(context, interaction->overlays[i - 1].node);
        if (ui_contains_point(node->bounds, input->pointer)) return i - 1;
        if (ui_overlay_modal(node)) break;
    }
    return SIZE_MAX;
}

static const char *focus_reveal(UiInteraction *interaction, UiNode *node, UiResolve resolve, void *context,
                                UiNotices *notices)
{
    const char *failure = ui_change_focus(interaction, node, resolve, context, notices);
    if (!failure) ui_reveal_focus(node);
    return failure;
}

static const char *hover_menu_item(UiInteraction *interaction, UiNode *menu, UiNode *item, UiResolve resolve,
                                   void *context, UiNotices *notices)
{
    UiNode *submenu = available_submenu(item);
    if (submenu) return ui_open_overlay(interaction, submenu, resolve, context, notices);
    if (!item->parent || item->parent->kind != UI_POPUPMENU) return NULL;
    UiNode *child = menu_branch(menu, item->parent);
    const char *failure = child ? ui_close_overlay(interaction, child, resolve, context, notices) : NULL;
    return failure ? failure : ui_change_focus(interaction, item, resolve, context, notices);
}

static const char *menu_keys(UiInteraction *interaction, UiNode *menu, const UiInputFrame *input, UiResolve resolve,
                             void *context, UiNotices *notices)
{
    UiNode *focused = resolve(context, interaction->focused);
    if (input->cancel) return ui_close_overlay(interaction, menu, resolve, context, notices);
    if (input->up || input->down || input->home || input->end) {
        UiNode *current = input->home || input->end ? NULL : focused;
        UiNode *next = next_focus(menu, current, input->up || input->end);
        return focus_reveal(interaction, next ? next : menu, resolve, context, notices);
    }
    if (input->activate && ui_inside_tree(focused, menu)) return ui_trigger(interaction, focused, resolve, context, notices);
    if (input->left && parent_menu(menu)) return ui_close_overlay(interaction, menu, resolve, context, notices);
    UiNode *submenu = input->right ? available_submenu(focused) : NULL;
    if (submenu && ui_inside_tree(focused, menu)) return ui_open_overlay(interaction, submenu, resolve, context, notices);
    UiNode *bar = menu_group(menu);
    if ((input->left || input->right) && bar && bar->kind == UI_MENUBAR) {
        size_t position = 0;
        while (position < bar->child_count && bar->children[position] != menu->parent) ++position;
        if (position == bar->child_count) return NULL;
        for (size_t i = 1; i < bar->child_count; ++i) {
            position = input->left ? (position ? position - 1 : bar->child_count - 1) : (position + 1) % bar->child_count;
            UiNode *item = bar->children[position];
            submenu = ui_focusable(item) ? available_submenu(item) : NULL;
            if (submenu) return ui_open_overlay(interaction, submenu, resolve, context, notices);
        }
    }
    return NULL;
}

static const char *menu_input(UiInteraction *interaction, UiNode *root, UiNode *menu, UiInputFrame input, bool moved,
                              UiResolve resolve, void *context, UiNotices *notices, bool *consumed)
{
    bool keys = input.cancel || input.up || input.down || input.left || input.right || input.home || input.end || input.activate;
    *consumed = keys || input.pointer_pressed || input.pointer_down || input.pointer_released || input.pointer_canceled ||
                input.wheel.x != 0 || input.wheel.y != 0;
    if (keys) return menu_keys(interaction, menu, &input, resolve, context, notices);

    UiNode *outer = menu_branch(menu, NULL);
    UiNode *surface = menu;
    while (surface && !pointer_in_bounds(&input, surface->bounds)) surface = parent_menu(surface);
    UiHit picked = {0};
    const char *failure = NULL;
    if (surface) {
        failure = pointer_hit(surface, &input, &picked);
    } else {
        UiNode *bar = menu_group(outer);
        if (bar && bar->kind == UI_MENUBAR && pointer_in_bounds(&input, bar->bounds)) {
            size_t index = overlay_at(interaction, &input, resolve, context);
            UiNode *scope = index == SIZE_MAX ? root : resolve(context, interaction->overlays[index].node);
            if (ui_inside_tree(bar, scope) && ui_focus_allowed(interaction, bar, resolve, context))
                failure = pointer_hit(scope, &input, &picked);
            if (picked.node && picked.node->parent == bar) surface = bar;
            else picked.node = NULL;
        }
    }
    UiNode *hit = picked.node;
    if (failure) return failure;
    if (!surface) {
        interaction->hovered = (ObjectHandle){0};
        if (input.pointer_pressed) return ui_close_overlay(interaction, outer, resolve, context, notices);
        return NULL;
    }
    if (surface->kind == UI_POPUPMENU && input.wheel.y != 0) {
        UiNode *child = menu_branch(menu, surface);
        if (child) failure = ui_close_overlay(interaction, child, resolve, context, notices);
        if (!failure) failure = ui_set_scroll(surface, (Vec2){0, fmax(0, surface->scroll.y - input.wheel.y * 32)});
        return failure;
    }
    if (moved && hit && hit->kind == UI_MENUITEM && !input.pointer_down && !input.pointer_pressed &&
        !input.pointer_released && !input.pointer_canceled) {
        interaction->hovered = hit->handle;
        return hover_menu_item(interaction, menu, hit, resolve, context, notices);
    }
    return pointer_input(interaction, surface, hit, &input, resolve, context, notices, consumed);
}

static void raise_window(UiInteraction *interaction, size_t index, UiResolve resolve, void *context)
{
    UiNode *window = resolve(context, interaction->overlays[index].node);
    size_t destination = retained_layer_count(interaction);
    for (size_t i = destination; i > index; --i) {
        UiOverlayEntry *entry = &interaction->overlays[i - 1];
        if (!ui_inside_tree(resolve(context, entry->node), window)) continue;
        UiOverlayEntry moving = *entry;
        --destination;
        memmove(entry, entry + 1, (destination - (i - 1)) * sizeof *entry);
        interaction->overlays[destination] = moving;
    }
}

UiPart ui_overlay_chrome_part(const UiNode *node, Vec2 pointer)
{
    if (!node || !ui_titled_overlay(node->kind)) return UI_PART_COUNT;
    if (ui_contains_point(ui_overlay_close(node), pointer)) return UI_PART_CLOSE;
    if (ui_contains_point(ui_window_grip(node), pointer)) return UI_PART_RESIZE;
    if (ui_contains_point(ui_overlay_title(node), pointer)) return UI_PART_TITLE_BAR;
    return UI_PART_COUNT;
}

static const char *overlay_chrome_input(UiInteraction *interaction, UiNode *node, const UiInputFrame *input,
                                       UiResolve resolve, void *context, UiNotices *notices, bool *handled)
{
    bool inside = pointer_in_bounds(input, input->viewport);
    UiPart part = inside && (input->pointer_pressed || input->pointer_released) ?
                  ui_overlay_chrome_part(node, input->pointer) : UI_PART_COUNT;
    if (inside && node && !input->pointer_touch) interaction->overlay_pointer = node->handle;
    UiOverlayCapture *capture = &interaction->overlay_capture;
    if (input->pointer_pressed && part != UI_PART_COUNT && (part == UI_PART_CLOSE || node->kind == UI_WINDOW)) {
        *capture = (UiOverlayCapture){node->handle, part, input->pointer, node->bounds};
        interaction->hovered = interaction->pressed = (ObjectHandle){0};
        *handled = true;
        UiNode *focused = resolve(context, interaction->focused);
        if (!ui_inside_tree(focused, node)) {
            size_t index = focus_layer(interaction, node, resolve, context);
            const char *failure = ui_change_focus(interaction, layer_focus(&interaction->overlays[index], node, resolve, context),
                                                  resolve, context, notices);
            if (failure) return failure;
        }
    }
    if (!capture->node.generation) return NULL;
    *handled = true;
    bool finished = input->pointer_released || input->pointer_canceled || !input->pointer_down;
    if (input->pointer_released && !input->pointer_canceled && part == UI_PART_CLOSE && capture->part == UI_PART_CLOSE &&
        object_handle_equal(capture->node, node->handle)) {
        *capture = (UiOverlayCapture){0};
        return ui_close_overlay(interaction, node, resolve, context, notices);
    }
    const char *failure = NULL;
    if (input->pointer_present && !input->pointer_canceled && (input->pointer_down || input->pointer_released)) {
        Vec2 delta = {input->pointer.x - capture->origin.x, input->pointer.y - capture->origin.y};
        if (capture->part == UI_PART_TITLE_BAR) {
            Vec2 pos = {capture->bounds.x + delta.x, capture->bounds.y + delta.y};
            if (pos.x != node->bounds.x || pos.y != node->bounds.y) failure = ui_move_window(node, pos, input->viewport);
        } else if (capture->part == UI_PART_RESIZE) {
            Vec2 size = {capture->bounds.width + delta.x, capture->bounds.height + delta.y};
            if (size.x != node->bounds.width || size.y != node->bounds.height) failure = ui_resize_window(node, size, input->viewport);
        }
    }
    if (finished) *capture = (UiOverlayCapture){0};
    return failure;
}

static void arm_drag(UiDrag *drag, UiNode *source, const UiNode *root, Vec2 position)
{
    if (!source) return;
    size_t item = SIZE_MAX;
    if (ui_has_items(source)) {
        item = ui_collection_at(source, position);
        UiCollection *collection = source->node_overrides->collection;
        if (item >= collection->count || collection->items[item].disabled || ui_tree_hit_marker(source, item, position)) return;
    }
    *drag = (UiDrag){.source = source->handle, .root = root->handle, .origin = position,
                     .armed = true, .from_pointer = true, .has_item = item != SIZE_MAX};
    if (drag->has_item) drag->item = ui_item_id(source, item);
}

static const char *update_interaction(UiInteraction *interaction, UiNode *root, UiInputFrame input, UiResolve resolve,
                                      void *context, UiNotices *notices, bool *consumed)
{
    *consumed = false;
    const char *failure = ui_prune_overlays(interaction, root, resolve, context, notices);
    if (failure) return failure;
    if (!object_handle_equal(interaction->root, root->handle)) {
        interaction->root = root->handle;
        reset_pointer_capture(interaction);
        interaction->pointer_present = false;
    }
    UiDrag *drag = &interaction->drag;
    bool live_drag = drag->active || drag->armed;
    bool source_available = live_drag && object_handle_equal(drag->root, root->handle) &&
                            ui_drag_source_available(interaction, resolve(context, drag->source), resolve, context);
    if (drag->active && (!source_available || input.cancel || input.pointer_canceled)) {
        drag->cancel = true;
        *consumed = true;
        return NULL;
    }
    if (drag->active && !drag->from_pointer && input.pointer_pressed && input.pointer_present) {
        drag->from_pointer = true;
        drag->origin = input.pointer;
    }
    if (drag->armed) {
        if (!source_available || input.cancel || input.pointer_canceled || (!input.pointer_down && !input.pointer_released)) {
            drag->armed = false;
        } else if (input.pointer_present) {
            Vec2 delta = {input.pointer.x - drag->origin.x, input.pointer.y - drag->origin.y};
            if (delta.x * delta.x + delta.y * delta.y >= 36) {
                drag->armed = false;
                drag->begin = true;
                interaction->pressed = (ObjectHandle){0};
                interaction->hovered = (ObjectHandle){0};
                interaction->color_capture = 0;
            }
        }
    }
    // Captures retain the raw pointer even when it cannot hover or hit a control.
    bool inside = pointer_in_bounds(&input, input.viewport);
    bool hover_present = inside && !input.pointer_touch;
    bool moved = hover_present && interaction->pointer_present &&
                 (input.pointer.x != interaction->pointer.x || input.pointer.y != interaction->pointer.y);
    bool hover_motion = moved || !interaction->pointer_present || interaction->pointer_outside;
    interaction->pointer = input.pointer;
    interaction->pointer_present = input.pointer_present && !input.pointer_touch;
    interaction->pointer_outside = !inside;
    interaction->overlay_pointer = (ObjectHandle){0};
    if (!inside) interaction->hovered = (ObjectHandle){0};
    bool acted = input.pointer_down || input.pointer_pressed || input.pointer_released || input.pointer_canceled ||
                 input.wheel.x != 0 || input.wheel.y != 0 || input.next || input.previous || input.left || input.right ||
                 input.up || input.down || input.activate || input.cancel || input.toggle_item || input.home || input.end;
    if (hover_motion) interaction->tooltip.blocked = false;
    if (acted || !hover_present || drag->active || drag->begin) {
        interaction->tooltip.blocked = acted;
        clear_tooltip(interaction);
    }
    bool dragging_pointer = drag->from_pointer && (drag->active || drag->begin);
    UiNode *layer = top_layer(interaction, resolve, context);
    UiNode *modal = top_modal(interaction, root, resolve, context);
    UiNode *focused = resolve(context, interaction->focused);
    if (!ui_inside_tree(focused, root) || !ui_focusable(focused) || !ui_focus_allowed(interaction, focused, resolve, context)) {
        UiNode *focus = layer ? layer_focus(&interaction->overlays[retained_layer_count(interaction) - 1], layer,
                                            resolve, context) : NULL;
        failure = ui_change_focus(interaction, focus, resolve, context, notices);
        if (failure) return failure;
    }
    const UiOverlayEntry *transient = transient_overlay(interaction);
    if (transient) {
        clear_tooltip(interaction);
        failure = popup_input(interaction, resolve(context, transient->node), &input, notices, consumed);
        if (failure || !(input.next || input.previous)) return failure;
    }
    if (layer && layer->kind == UI_POPUPMENU) {
        clear_tooltip(interaction);
        if (!input.next && !input.previous) return menu_input(interaction, root, layer, input, moved, resolve, context, notices, consumed);
        *consumed = true;
        failure = ui_close_overlay(interaction, menu_branch(layer, NULL), resolve, context, notices);
        if (failure) return failure;
        layer = top_layer(interaction, resolve, context);
        modal = top_modal(interaction, root, resolve, context);
    }
    UiNode *pointer_root = root;
    if (layer) {
        if (!dragging_pointer && (input.cancel || (input.pointer_pressed && !pointer_in_bounds(&input, layer->bounds) &&
                                                   ui_overlay_dismiss_outside(layer)))) {
            *consumed = true;
            return ui_close_overlay(interaction, layer, resolve, context, notices);
        }
        UiNode *capture = resolve(context, interaction->overlay_capture.node);
        UiNode *pressed = dragging_pointer ? NULL : resolve(context, interaction->pressed);
        size_t hit = pressed && !input.pointer_pressed ? focus_layer(interaction, pressed, resolve, context) :
                     overlay_at(interaction, &input, resolve, context);
        UiNode *pointer_layer = capture ? capture : hit != SIZE_MAX ? resolve(context, interaction->overlays[hit].node) : NULL;
        if (!capture && input.pointer_pressed && pointer_layer && pointer_layer->kind == UI_WINDOW && !ui_overlay_modal(pointer_layer)) {
            raise_window(interaction, hit, resolve, context);
        }
        bool handled = false;
        if (!dragging_pointer) failure = overlay_chrome_input(interaction, pointer_layer, &input, resolve, context, notices, &handled);
        if (handled) *consumed = true;
        if (failure || handled) return failure;
        pointer_root = pointer_layer ? pointer_layer : modal ? NULL : root;
    }
    if (modal || (pointer_root && pointer_root != root)) {
        *consumed |= input.pointer_pressed || input.pointer_down || input.pointer_released ||
                     input.pointer_canceled || input.wheel.x != 0 || input.wheel.y != 0;
    }
    if (modal) *consumed |= input.next || input.previous || input.activate || input.toggle_item ||
                          input.left || input.right || input.up || input.down || input.home || input.end;
    UiHit hit = {.track_tooltip = hover_present && !interaction->tooltip.blocked && !dragging_pointer,
                 .find_source = input.pointer_pressed && !drag->active,
                 .find_target = dragging_pointer && !input.pointer_outside};
    failure = pointer_hit(pointer_root, &input, &hit);
    if (failure) return failure;
    if (dragging_pointer) {
        drag->candidate = hit.drag ? hit.drag->handle : (ObjectHandle){0};
        if (input.pointer_present) drag->position = input.pointer;
        drag->release = input.pointer_released;
        drag->cancel = !input.pointer_down && !input.pointer_released;
        *consumed = true;
        return scroll_drag_target(drag, hit.drag, &input);
    }
    if (drag->active && input.activate) {
        focused = resolve(context, interaction->focused);
        bool target = ui_drag_registered(focused, false) && ui_drag_drop_point(focused, input.viewport, &drag->position, false);
        drag->candidate = target ? focused->handle : (ObjectHandle){0};
        drag->release = true;
        *consumed = true;
        return NULL;
    }
    if (pointer_root) {
        UiNode *tip = hit.tooltip;
        if (tip && ui_overlay_path_visible(tip, root, false)) {
            if (!object_handle_equal(interaction->tooltip.node, tip->handle) || input.now < interaction->tooltip.since) {
                interaction->tooltip.node = tip->handle;
                interaction->tooltip.since = input.now;
            }
            interaction->tooltip.shown = input.now - interaction->tooltip.since >= tip->node_overrides->tooltip_delay;
        } else {
            clear_tooltip(interaction);
        }
        if (input.pointer_pressed && !drag->active) {
            drag->armed = false;
            arm_drag(drag, hit.drag, root, input.pointer);
            *consumed |= drag->armed;
        }
        if (input.pointer_released) drag->armed = false;
        failure = pointer_input(interaction, pointer_root, hit.node, &input, resolve, context, notices, consumed);
        if (failure) return failure;
    } else {
        interaction->hovered = (ObjectHandle){0};
        clear_tooltip(interaction);
    }
    focused = resolve(context, interaction->focused);
    bool horizontal = input.left || input.right;
    bool vertical = input.up || input.down;
    if (focused && focused->kind == UI_MENUITEM && focused->parent && focused->parent->kind == UI_MENUBAR &&
        !input.next && !input.previous) {
        if (vertical && available_submenu(focused)) {
            *consumed = true;
            return ui_open_overlay(interaction, ui_submenu(focused), resolve, context, notices);
        }
        if (horizontal || input.home || input.end) {
            *consumed = true;
            UiNode *current = input.home || input.end ? NULL : focused;
            UiNode *next = next_focus(focused->parent, current, input.left || input.end);
            return focus_reveal(interaction, next, resolve, context, notices);
        }
    }
    if (ui_has_items(focused) && !input.next && !input.previous) {
        if (horizontal || vertical || input.home || input.end) {
            *consumed = true;
            return move_collection(focused, &input, notices);
        }
        if (input.toggle_item) {
            UiCollection *collection = focused->node_overrides->collection;
            size_t index = collection->active;
            *consumed = true;
            if (index >= collection->count) return move_collection(focused, &input, notices);
            if (collection->items[index].disabled) return NULL;
            return ui_change_item_selection(focused, collection->items[index].id,
                                           !collection->multiple || !collection->items[index].selected, notices);
        }
    }
    bool dropdown = ui_has_popup(focused);
    bool options = focused && focused->kind == UI_OPTIONBUTTON && !dropdown;
    if (focused && focused->kind == UI_COLORPICKER && !input.next && !input.previous &&
        (horizontal || vertical || input.home || input.end)) {
        *consumed = true;
        return ui_picker_editing(focused) ? NULL : picker_keys(focused, &input, notices);
    }
    if (dropdown && input.down && !input.next && !input.previous) {
        *consumed = true;
        return ui_trigger(interaction, focused, resolve, context, notices);
    }
    bool editing = !drag->active && ui_editable(focused);
    bool multiline = editing && focused->kind == UI_TEXTAREA;
    if (editing && focused->kind == UI_SPINBOX && vertical && !input.next && !input.previous) {
        *consumed = true;
        return spin_step(focused, input.up ? 1 : -1, notices);
    }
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
    if (focused && (ui_slider_kind(focused->kind) || ui_scrollbar_kind(focused->kind)) && !input.next && !input.previous) {
        UiRangeGeometry geometry = ui_range_geometry(focused);
        if (geometry.horizontal ? horizontal : vertical) {
            bool negative = geometry.horizontal ? input.left : input.up;
            int direction = negative != geometry.reverse ? -1 : 1;
            *consumed = true;
            return step_range_value(focused, direction, notices);
        }
    }
    if (input.next || input.previous || (vertical && !multiline) ||
        (horizontal && !options && !editing)) {
        size_t index = focus_layer(interaction, focused, resolve, context);
        UiNode *scope = index != SIZE_MAX ? resolve(context, interaction->overlays[index].node) : modal ? modal : root;
        UiNode *next = next_focus(scope, focused, input.previous || input.up || input.left);
        if (!next && ui_overlay_kind(scope->kind)) next = scope;
        failure = focus_reveal(interaction, next, resolve, context, notices);
        if (!failure && next) *consumed = true;
        return failure;
    }
    if (ui_editable(focused)) {
        return NULL;
    }
    if (focused && horizontal && options) {
        int direction = input.left ? -1 : 1;
        *consumed = true;
        return option_move(focused, direction, notices);
    }
    if (focused && input.activate) {
        *consumed = true;
        return ui_trigger(interaction, focused, resolve, context, notices);
    }
    return NULL;
}

const char *ui_update(UiInteraction *interaction, UiNode *root, UiInputFrame input, UiResolve resolve, void *context,
                     UiNotices *notices, bool *consumed)
{
    const char *failure = update_interaction(interaction, root, input, resolve, context, notices, consumed);
    // Keyboard and wheel paths can finish a frame without reaching the pointer handler.
    if (input.pointer_released || input.pointer_canceled || !input.pointer_down) {
        interaction->pressed = (ObjectHandle){0};
        interaction->color_capture = 0;
        interaction->range_capture = UI_PART_COUNT;
    }
    return failure;
}
