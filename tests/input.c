#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <limits.h>

#include "input.h"
#include "input_trace.h"
#include "ui_input.h"
#include "ui_internal.h"

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); \
        return 1; \
    } \
} while (0)

static const SDL_WindowID window_id = 41;

static UiNode *split_lookup(void *context, ObjectHandle handle)
{
    UiNode *node = context;
    return object_handle_equal(ui_handle(node), handle) ? node : NULL;
}

static int split_drag(void)
{
    UiNode *split = NULL, *first = NULL, *second = NULL;
    CHECK(!ui_create(UI_HSPLIT, (Text){0}, (Text){0}, ui_default_style(UI_HSPLIT), 0, &split));
    UiStyle pane = ui_default_style(UI_PANEL);
    pane.minimum.x = 20;
    CHECK(!ui_create(UI_PANEL, (Text){0}, (Text){0}, pane, UI_STYLE_MINIMUM, &first));
    CHECK(!ui_create(UI_PANEL, (Text){0}, (Text){0}, pane, UI_STYLE_MINIMUM, &second));
    CHECK(ui_reserve_children(split, 2));
    ui_attach(split, first);
    ui_attach(split, second);
    ui_set_handle(split, (ObjectHandle){1, 1});
    CHECK(!ui_layout(split, NULL, (Vec2){0, 0}, (Vec2){106, 30}));
    CHECK(ui_bounds(first).width == 50);
    UiInteraction interaction = {0};
    UiNotices notices = {0};
    UiInputFrame frame = {.pointer = {51, 10}, .viewport = {0, 0, 106, 30}, .pointer_present = true,
                          .pointer_pressed = true, .pointer_down = true};
    bool consumed;
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.pressed, ui_handle(split)));
    frame.pointer = (Vec2){71, 100};
    frame.pointer_pressed = false;
    frame.pointer_outside = true;
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed) && consumed);
    CHECK(!ui_layout(split, NULL, (Vec2){0, 0}, (Vec2){106, 30}));
    CHECK(ui_bounds(first).width == 70 && ui_bounds(second).x == 76);
    frame.pointer_down = false;
    frame.pointer_canceled = true;
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed));
    CHECK(interaction.pressed.generation == 0);
    frame = (UiInputFrame){.left = true};
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed) && consumed);
    double fraction = ui_layout_options(split).split;
    CHECK(fraction > 0.649 && fraction < 0.651);

    CHECK(!ui_layout(split, NULL, (Vec2){0, 0}, (Vec2){106, 30}));
    frame = (UiInputFrame){.pointer = {ui_bounds(first).width + 1, 10}, .viewport = {0, 0, 106, 30},
                           .pointer_present = true, .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.pressed, ui_handle(split)));
    UiStyle style = ui_authored_style(split);
    style.enabled = false;
    CHECK(!ui_set_style(split, style, 0));
    frame.pointer_pressed = false;
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed));
    CHECK(interaction.focused.generation == 0 && interaction.pressed.generation == 0);
    style.enabled = true;
    CHECK(!ui_set_style(split, style, 0));
    frame.pointer.x = 88;
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed) && !consumed);
    CHECK(ui_layout_options(split).split == fraction);
    frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed));
    frame.pointer = (Vec2){ui_bounds(first).width + 1, 10};
    frame.pointer_released = false;
    frame.pointer_pressed = frame.pointer_down = true;
    CHECK(!ui_update(&interaction, split, frame, split_lookup, split, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.pressed, ui_handle(split)));
    ui_discard_notices(&notices);
    ui_destroy(second);
    ui_destroy(first);
    ui_destroy(split);
    return 0;
}

static UiNode *page_lookup(void *context, ObjectHandle handle)
{
    UiNode **nodes = context;
    for (size_t i = 0; i < 3; ++i) {
        if (object_handle_equal(ui_handle(nodes[i]), handle)) return nodes[i];
    }
    return NULL;
}

static int signed_layer_input(void)
{
    UiNode *nodes[3] = {0};
    CHECK(!ui_create(UI_PANEL, (Text){0}, (Text){0}, ui_default_style(UI_PANEL), 0, &nodes[0]));
    for (size_t i = 1; i < 3; ++i) {
        UiStyle style = ui_default_style(UI_BUTTON);
        style.size = (Vec2){40, 30};
        CHECK(!ui_create(UI_BUTTON, (Text){0}, (Text){0}, style, UI_STYLE_SIZE, &nodes[i]));
        ui_set_signal(nodes[i], UI_EVENT_PRESSED, (ObjectHandle){(uint32_t)i + 100, 1});
    }
    for (size_t i = 0; i < 3; ++i) ui_set_handle(nodes[i], (ObjectHandle){(uint32_t)i + 1, 1});
    CHECK(ui_reserve_children(nodes[0], 2));
    ui_attach(nodes[0], nodes[1]);
    ui_attach(nodes[0], nodes[2]);
    CHECK(!ui_layout(nodes[0], NULL, (Vec2){0, 0}, (Vec2){50, 40}));

    const int cases[][3] = {{-1, 0, 2}, {1, 0, 1}, {-1, -1, 2}, {0, 0, 2},
                            {INT_MIN, INT_MAX, 2}, {INT_MAX, INT_MIN, 1}};
    UiInteraction interaction = {0};
    UiNotices notices = {0};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        for (size_t j = 1; j < 3; ++j) {
            UiStyle style = ui_authored_style(nodes[j]);
            style.layer = cases[i][j - 1];
            CHECK(!ui_set_style(nodes[j], style, 0));
        }
        uint32_t expected = (uint32_t)cases[i][2];
        UiInputFrame frame = {.pointer = {10, 10}, .viewport = {0, 0, 50, 40}, .pointer_present = true,
                              .pointer_pressed = true, .pointer_down = true};
        bool consumed;
        CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
        CHECK(object_handle_equal(interaction.pressed, ui_handle(nodes[expected])));
        frame.pointer_pressed = frame.pointer_down = false;
        frame.pointer_released = true;
        CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
        CHECK(notices.count == 1 && object_handle_equal(ui_notice_items(&notices)[0].signal,
                                                        (ObjectHandle){expected + 100, 1}));
        ui_discard_notices(&notices);
    }
    for (size_t i = 3; i-- > 0;) ui_destroy(nodes[i]);
    return 0;
}

static int tab_input(void)
{
    UiNode *nodes[3] = {0};
    CHECK(!ui_create(UI_TABPANEL, (Text){0}, (Text){0}, ui_default_style(UI_TABPANEL), 0, &nodes[0]));
    for (size_t i = 1; i < 3; ++i) {
        CHECK(!ui_create(UI_BUTTON, text_from_cstr(i == 1 ? "One" : "Two"), (Text){0},
                         ui_default_style(UI_BUTTON), 0, &nodes[i]));
    }
    for (size_t i = 0; i < 3; ++i) ui_set_handle(nodes[i], (ObjectHandle){(uint32_t)i + 1, 1});
    CHECK(ui_reserve_children(nodes[0], 2));
    ui_attach(nodes[0], nodes[1]);
    ui_attach(nodes[0], nodes[2]);
    CHECK(!ui_layout(nodes[0], NULL, (Vec2){0, 0}, (Vec2){90, 50}));
    CHECK(ui_focusable(nodes[1]) && !ui_focusable(nodes[2]));
    UiInteraction interaction = {0};
    UiNotices notices = {0};
    UiInputFrame frame = {.pointer = {40, 10}, .viewport = {0, 0, 90, 50}, .pointer_present = true,
                          .pointer_pressed = true, .pointer_down = true};
    bool consumed;
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_tab_index(nodes[0]) == 0);
    frame.pointer_pressed = frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_tab_index(nodes[0]) == 1 && !ui_focusable(nodes[1]) && ui_focusable(nodes[2]));
    frame = (UiInputFrame){.left = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_tab_index(nodes[0]) == 0);
    frame = (UiInputFrame){.next = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[1])));
    UiStyle disabled = ui_authored_style(nodes[2]);
    disabled.enabled = false;
    CHECK(!ui_set_style(nodes[2], disabled, 0));
    CHECK(!ui_layout(nodes[0], NULL, (Vec2){0, 0}, (Vec2){90, 50}));
    frame = (UiInputFrame){.pointer = {40, 10}, .viewport = {0, 0, 90, 50}, .pointer_present = true,
                           .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_tab_index(nodes[0]) == 0 && object_handle_equal(interaction.focused, ui_handle(nodes[1])));
    ui_discard_notices(&notices);
    for (size_t i = 3; i-- > 0;) ui_destroy(nodes[i]);
    return 0;
}

static int range_input(void)
{
    UiNode *slider = NULL;
    CHECK(!ui_create(UI_VSLIDER, (Text){0}, (Text){0}, ui_default_style(UI_VSLIDER), 0, &slider));
    ui_set_handle(slider, (ObjectHandle){1, 1});
    CHECK(!ui_set_range(slider, (UiRange){.minimum = 0, .maximum = 100, .step = 10}));
    CHECK(!ui_layout(slider, NULL, (Vec2){0, 0}, (Vec2){16, 100}));
    UiInteraction interaction = {0};
    UiNotices notices = {0};
    bool consumed;
    UiInputFrame frame = {.pointer = {8, 25}, .viewport = {0, 0, 16, 100},
                          .pointer_present = true, .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, slider, frame, split_lookup, slider, &notices, &consumed) && consumed);
    CHECK(ui_range(slider).value == 80);
    frame = (UiInputFrame){.up = true};
    CHECK(!ui_update(&interaction, slider, frame, split_lookup, slider, &notices, &consumed) && consumed);
    CHECK(ui_range(slider).value == 90);
    UiRangeStyle presentation = ui_range_style(slider);
    presentation.reversed = true;
    CHECK(!ui_set_range_style(slider, presentation));
    CHECK(!ui_update(&interaction, slider, frame, split_lookup, slider, &notices, &consumed) && consumed);
    CHECK(ui_range(slider).value == 80);
    ui_destroy(slider);

    UiNode *bar = NULL;
    CHECK(!ui_create(UI_HSCROLLBAR, (Text){0}, (Text){0}, ui_default_style(UI_HSCROLLBAR), 0, &bar));
    ui_set_handle(bar, (ObjectHandle){2, 1});
    CHECK(!ui_set_range(bar, (UiRange){.minimum = 0, .maximum = 100, .step = 10, .value = 40}));
    CHECK(!ui_set_range_style(bar, (UiRangeStyle){.page = 100}));
    CHECK(!ui_layout(bar, NULL, (Vec2){0, 0}, (Vec2){100, 16}));
    interaction = (UiInteraction){0};
    frame = (UiInputFrame){.pointer = {25, 8}, .viewport = {0, 0, 100, 16},
                           .pointer_present = true, .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, bar, frame, split_lookup, bar, &notices, &consumed) && consumed);
    CHECK(ui_range(bar).value == 40);
    frame.pointer.x = 45;
    frame.pointer_pressed = false;
    CHECK(!ui_update(&interaction, bar, frame, split_lookup, bar, &notices, &consumed) && consumed);
    CHECK(ui_range(bar).value == 80);
    ui_destroy(bar);
    ui_discard_notices(&notices);
    return 0;
}

static int choice_popup_input(void)
{
    FontStore fonts = {0};
    Font *font;
    CHECK(!font_default(&fonts, &font));
    UiNode *nodes[3] = {0};
    CHECK(!ui_create(UI_PANEL, (Text){0}, (Text){0}, ui_default_style(UI_PANEL), 0, &nodes[0]));
    CHECK(!ui_create(UI_OPTIONBUTTON, (Text){0}, (Text){0}, ui_default_style(UI_OPTIONBUTTON), 0, &nodes[1]));
    CHECK(!ui_create(UI_MENUBUTTON, (Text){0}, text_from_cstr("Tools"), ui_default_style(UI_MENUBUTTON), 0, &nodes[2]));
    Text choices[] = {text_from_cstr("One"), text_from_cstr("Two"), text_from_cstr("Three"), text_from_cstr("Four")};
    CHECK(!ui_set_options(nodes[1], choices, 4, 0));
    CHECK(!ui_enable_dropdown(nodes[1]));
    CHECK(!ui_set_options(nodes[2], choices, 4, -1));
    for (size_t i = 0; i < 3; ++i) ui_set_handle(nodes[i], (ObjectHandle){(uint32_t)i + 1, 1});
    ObjectHandle change = {4, 1};
    ui_set_signal(nodes[1], UI_EVENT_CHANGED, change);
    ui_set_signal(nodes[2], UI_EVENT_CHANGED, change);
    CHECK(ui_reserve_children(nodes[0], 2));
    ui_attach(nodes[0], nodes[1]);
    ui_attach(nodes[0], nodes[2]);
    UiStyle style = ui_style(nodes[2]);
    style.offset.x = 100;
    CHECK(!ui_set_style(nodes[2], style, 0));
    CHECK(!ui_layout(nodes[0], font, (Vec2){0, 0}, (Vec2){200, 74}));

    UiInteraction interaction = {0};
    UiNotices notices = {0};
    Rect viewport = {0, 0, 200, 74};
    bool consumed;
    UiInputFrame frame = {.viewport = viewport, .pointer = {10, 10}, .pointer_present = true,
                          .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count);
    frame.pointer_down = frame.pointer_pressed = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 1 && interaction.overlays[0].transient &&
          object_handle_equal(interaction.overlays[0].node, ui_handle(nodes[1])) && ui_selected(nodes[1]) == 0);
    frame = (UiInputFrame){.viewport = viewport, .down = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.choices.active == 1 && notices.count == 0);
    frame.down = false;
    frame.activate = true;
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count && ui_selected(nodes[1]) == 1 && notices.count == 1);
    int64_t selection;
    CHECK(value_as_integer(ui_notice_items(&notices)[0].argument, &selection) && selection == 1);
    ui_discard_notices(&notices);

    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    frame = (UiInputFrame){.viewport = viewport, .pointer = {150, 10}, .pointer_present = true,
                          .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count && object_handle_equal(interaction.focused, ui_handle(nodes[1])));

    CHECK(!ui_change_focus(&interaction, nodes[2], page_lookup, nodes, &notices));
    CHECK(!ui_trigger(&interaction, nodes[2], page_lookup, nodes, &notices));
    frame = (UiInputFrame){.viewport = viewport, .pointer = {160, 32}, .pointer_present = true,
                          .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.choices.pressed == 0);
    frame.pointer_down = frame.pointer_pressed = false;
    frame.pointer_outside = frame.pointer_released = true;
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 1 && interaction.pointer_outside &&
          interaction.choices.pressed == SIZE_MAX && ui_selected(nodes[2]) == -1 && notices.count == 0);
    CHECK(!ui_trigger(&interaction, nodes[2], page_lookup, nodes, &notices));
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(!ui_trigger(&interaction, nodes[2], page_lookup, nodes, &notices));
        frame = (UiInputFrame){.viewport = viewport, .pointer = {160, 32}, .wheel = {0, -3},
                              .pointer_present = true};
        CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
        size_t selected = interaction.choices.first;
        CHECK(selected > 0);
        frame.wheel.y = 0;
        frame.pointer_down = frame.pointer_pressed = true;
        CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
        frame.pointer_down = frame.pointer_pressed = false;
        frame.pointer_released = true;
        CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
        CHECK(!interaction.overlay_count && ui_selected(nodes[2]) == (int64_t)selected && notices.count == i + 1);
        CHECK(value_as_integer(ui_notice_items(&notices)[i].argument, &selection) && selection == (int64_t)selected);
        CHECK(text_equal(ui_text(nodes[2]), text_from_cstr("Tools")));
    }
    CHECK(!ui_trigger(&interaction, nodes[2], page_lookup, nodes, &notices));
    frame = (UiInputFrame){.viewport = viewport, .cancel = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count && notices.count == 2);
    CHECK(!ui_trigger(&interaction, nodes[2], page_lookup, nodes, &notices));
    frame = (UiInputFrame){.viewport = viewport, .next = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count && object_handle_equal(interaction.focused, ui_handle(nodes[1])));

    style.offset.y = 48;
    CHECK(!ui_set_style(nodes[2], style, 0));
    CHECK(!ui_layout(nodes[0], font, (Vec2){0, 0}, (Vec2){200, 74}));
    CHECK(!ui_change_focus(&interaction, nodes[2], page_lookup, nodes, &notices));
    CHECK(!ui_trigger(&interaction, nodes[2], page_lookup, nodes, &notices));
    frame = (UiInputFrame){.viewport = viewport, .pointer = {160, 44}, .pointer_present = true,
                          .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.choices.pressed < 4);
    frame.pointer = (Vec2){160, 70};
    frame.pointer_down = frame.pointer_pressed = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, nodes[0], frame, page_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 1 && notices.count == 2);

    ui_discard_notices(&notices);
    ui_dispose_interaction(&interaction);
    for (size_t i = 3; i-- > 0;) ui_destroy(nodes[i]);
    font_destroy(font);
    font_store_destroy(&fonts);
    return 0;
}

static int color_picker_input(void)
{
    FontStore fonts = {0};
    Font *font;
    CHECK(!font_default(&fonts, &font));
    UiNode *picker = NULL;
    CHECK(!ui_create(UI_COLORPICKER, (Text){0}, (Text){0}, ui_default_style(UI_COLORPICKER), 0, &picker));
    ui_set_handle(picker, (ObjectHandle){1, 1});
    ui_set_signal(picker, UI_EVENT_CHANGED, (ObjectHandle){3, 1});
    CHECK(!ui_set_color(picker, 0x00402080u));
    CHECK(!ui_layout(picker, font, (Vec2){0, 0}, (Vec2){184, 144}));

    UiInteraction interaction = {0};
    UiNotices notices = {0};
    Rect viewport = {0, 0, 224, 200};
    bool consumed;
    UiInputFrame frame = {.viewport = viewport, .pointer = {100, 45}, .pointer_present = true,
                          .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, picker, frame, split_lookup, picker, &notices, &consumed) && consumed);
    CHECK(interaction.color_capture == 1 && notices.count == 1);
    frame.pointer = (Vec2){216, 130};
    frame.pointer_pressed = false;
    CHECK(!ui_update(&interaction, picker, frame, split_lookup, picker, &notices, &consumed) && consumed);
    CHECK(ui_color(picker) == 0xff402080u);
    frame.pointer_released = true;
    frame.pointer_down = false;
    CHECK(!ui_update(&interaction, picker, frame, split_lookup, picker, &notices, &consumed) && consumed);
    CHECK(interaction.color_capture == 0 && notices.count == 2);
    CHECK(ui_notice_items(&notices)[1].argument.kind == VALUE_COLOR &&
          ui_notice_items(&notices)[1].argument.as.color == 0xff402080u);
    frame = (UiInputFrame){.viewport = viewport, .down = true, .right = true};
    CHECK(!ui_update(&interaction, picker, frame, split_lookup, picker, &notices, &consumed) && consumed);
    CHECK(ui_color(picker) == 0xff412080u);
    frame = (UiInputFrame){.viewport = viewport, .up = true, .home = true};
    CHECK(!ui_update(&interaction, picker, frame, split_lookup, picker, &notices, &consumed) && consumed);
    CHECK(ui_color(picker) == 0x00412080u);
    ui_discard_notices(&notices);
    ui_destroy(picker);

    UiNode *button = NULL;
    CHECK(!ui_create(UI_COLORPICKERBUTTON, (Text){0}, text_from_cstr("Paint"),
                     ui_default_style(UI_COLORPICKERBUTTON), 0, &button));
    ui_set_handle(button, (ObjectHandle){2, 1});
    CHECK(!ui_set_color(button, 0x6f886380u));
    CHECK(!ui_layout(button, font, (Vec2){0, 0}, (Vec2){88, 24}));
    interaction = (UiInteraction){0};
    frame = (UiInputFrame){.viewport = viewport, .pointer = {10, 10}, .pointer_present = true,
                           .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, button, frame, split_lookup, button, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count);
    frame.pointer_pressed = frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, button, frame, split_lookup, button, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 1 && interaction.overlays[0].transient &&
          object_handle_equal(interaction.overlays[0].node, ui_handle(button)));
    frame = (UiInputFrame){.viewport = viewport, .pointer = {100, 65}, .pointer_present = true,
                          .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, button, frame, split_lookup, button, &notices, &consumed) && consumed);
    CHECK(interaction.color_capture == 1);
    frame.pointer = (Vec2){220, 195};
    frame.pointer_pressed = false;
    CHECK(!ui_update(&interaction, button, frame, split_lookup, button, &notices, &consumed) && consumed);
    CHECK(ui_color(button) == 0xff886380u);
    frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, button, frame, split_lookup, button, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 1 && !interaction.color_capture);
    frame = (UiInputFrame){.viewport = viewport, .up = true, .end = true};
    CHECK(!ui_update(&interaction, button, frame, split_lookup, button, &notices, &consumed) && consumed);
    CHECK(ui_color(button) == 0xff8863ffu);
    frame = (UiInputFrame){.viewport = viewport, .cancel = true};
    CHECK(!ui_update(&interaction, button, frame, split_lookup, button, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count && ui_color(button) == 0xff8863ffu);
    ui_discard_notices(&notices);
    ui_dispose_interaction(&interaction);
    ui_destroy(button);
    font_destroy(font);
    font_store_destroy(&fonts);
    return 0;
}

static int picker_click(UiNode *node, UiInteraction *interaction, UiNotices *notices, Vec2 point)
{
    UiInputFrame frame = {.viewport = {0, 0, 300, 206}, .pointer = point, .pointer_present = true,
                          .pointer_pressed = true, .pointer_down = true};
    bool consumed;
    CHECK(!ui_update(interaction, node, frame, split_lookup, node, notices, &consumed) && consumed);
    frame.pointer_pressed = frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(interaction, node, frame, split_lookup, node, notices, &consumed) && consumed);
    return 0;
}

static int picker_enter(UiNode *node, UiInteraction *interaction, UiNotices *notices, unsigned channel, const char *entry)
{
    double y = channel == 4 ? 186 : 75 + channel * 27.7;
    CHECK(!picker_click(node, interaction, notices, (Vec2){250, y}));
    bool consumed = false;
    CHECK(!ui_apply_picker_edit(node, &(UiEditInput){.text = text_from_cstr(entry)}, notices, &consumed) && consumed);
    CHECK(!ui_apply_picker_edit(node, &(UiEditInput){.submit = true}, notices, &consumed) && consumed);
    return 0;
}

static int color_picker_modes_input(void)
{
    FontStore fonts = {0};
    Font *font;
    CHECK(!font_default(&fonts, &font));
    UiNode *picker = NULL;
    CHECK(!ui_create(UI_COLORPICKER, (Text){0}, (Text){0}, ui_default_style(UI_COLORPICKER), 0, &picker));
    ui_set_handle(picker, (ObjectHandle){1, 1});
    ui_set_signal(picker, UI_EVENT_CHANGED, (ObjectHandle){3, 1});
    UiPickerMode mode = UI_PICKER_RGBA255;
    CHECK(!ui_enable_color_picker_modes(picker, &mode));
    CHECK(!ui_set_color(picker, 0x12345680u));
    CHECK(!ui_layout(picker, font, (Vec2){0, 0}, (Vec2){300, 206}));
    UiInteraction interaction = {0};
    UiNotices notices = {0};
    for (unsigned repeat = 0; repeat < 10; ++repeat) {
        for (unsigned i = 0; i < UI_PICKER_MODE_COUNT; ++i) {
            CHECK(!picker_click(picker, &interaction, &notices, (Vec2){42 + 72 * i, 20}));
            CHECK(mode == (UiPickerMode)i && ui_color(picker) == 0x12345680u && notices.count == 0);
        }
    }
    CHECK(!ui_set_color(picker, 0x80808080u));
    CHECK(!picker_click(picker, &interaction, &notices, (Vec2){186, 20}));
    CHECK(!picker_enter(picker, &interaction, &notices, 0, "240"));
    CHECK(ui_color(picker) == 0x80808080u && notices.count == 0);
    CHECK(!picker_enter(picker, &interaction, &notices, 1, "100"));
    CHECK(ui_color(picker) == 0x00008080u && notices.count == 1);
    CHECK(!picker_enter(picker, &interaction, &notices, 2, "100"));
    CHECK(ui_color(picker) == 0x0000ff80u && notices.count == 2);
    CHECK(!picker_click(picker, &interaction, &notices, (Vec2){258, 20}));
    CHECK(mode == UI_PICKER_HSL && notices.count == 2);
    CHECK(!picker_enter(picker, &interaction, &notices, 1, "0"));
    CHECK(ui_color(picker) == 0x80808080u && notices.count == 3);
    CHECK(!picker_enter(picker, &interaction, &notices, 0, "120"));
    CHECK(ui_color(picker) == 0x80808080u && notices.count == 3);
    CHECK(!picker_enter(picker, &interaction, &notices, 1, "100"));
    CHECK(ui_color(picker) == 0x01ff0180u && notices.count == 4);
    CHECK(!picker_enter(picker, &interaction, &notices, 2, "50"));
    CHECK(ui_color(picker) == 0x00ff0080u && notices.count == 5);
    CHECK(!picker_enter(picker, &interaction, &notices, 3, "0"));
    CHECK(ui_color(picker) == 0x00ff0000u && notices.count == 6);
    CHECK(!picker_click(picker, &interaction, &notices, (Vec2){114, 20}));
    CHECK(!picker_enter(picker, &interaction, &notices, 0, "1.0"));
    CHECK(ui_color(picker) == 0xffff0000u);
    CHECK(!picker_enter(picker, &interaction, &notices, 3, "0.502"));
    CHECK(ui_color(picker) == 0xffff0080u);
    CHECK(!picker_enter(picker, &interaction, &notices, 3, "1.001"));
    CHECK(ui_color(picker) == 0xffff0080u);
    CHECK(!picker_click(picker, &interaction, &notices, (Vec2){42, 20}));
    CHECK(!picker_enter(picker, &interaction, &notices, 1, "0"));
    CHECK(ui_color(picker) == 0xff000080u);
    CHECK(!picker_enter(picker, &interaction, &notices, 4, "#11223344"));
    CHECK(ui_color(picker) == 0x11223344u);
    CHECK(!picker_enter(picker, &interaction, &notices, 4, "AABBCC"));
    CHECK(ui_color(picker) == 0xaabbccffu);
    // Reapplying exact converted components must round-trip RGBA bytes.
    const unsigned channels[] = {0, 1, 17, 63, 127, 128, 191, 254, 255};
    for (size_t r = 0; r < sizeof channels / sizeof *channels; ++r) {
        for (size_t g = 0; g < sizeof channels / sizeof *channels; ++g) {
            for (size_t b = 0; b < sizeof channels / sizeof *channels; ++b) {
                uint32_t color = channels[r] << 24 | channels[g] << 16 | channels[b] << 8 | 128u;
                CHECK(!ui_set_color(picker, color));
                for (unsigned representation = UI_PICKER_RGBA1; representation <= UI_PICKER_HSL; ++representation) {
                    mode = (UiPickerMode)representation;
                    for (unsigned channel = 0; channel < UI_COLOR_CHANNELS; ++channel) {
                        CHECK(!ui_picker_set_component(picker, channel, ui_picker_component(picker, channel)));
                        CHECK(ui_color(picker) == color);
                    }
                }
            }
        }
    }
    ui_discard_notices(&notices);
    ui_dispose_interaction(&interaction);
    ui_destroy(picker);
    font_destroy(font);
    font_store_destroy(&fonts);
    return 0;
}

static int collection_input(void)
{
    UiNode *grid = NULL;
    CHECK(!ui_create(UI_GRIDVIEW, (Text){0}, (Text){0}, ui_default_style(UI_GRIDVIEW), 0, &grid));
    ui_set_handle(grid, (ObjectHandle){1, 1});
    UiItemSpec items[120];
    for (size_t i = 0; i < 120; ++i) items[i] = (UiItemSpec){.id = (int64_t)i + 100, .text = text_from_cstr("Item"), .disabled = i == 1};
    CHECK(!ui_set_items(grid, items, 120, (Vec2){32, 22}, true));
    ui_set_signal(grid, UI_EVENT_CHANGED, (ObjectHandle){2, 1});
    ui_set_signal(grid, UI_EVENT_ACTIVATED, (ObjectHandle){3, 1});
    CHECK(!ui_layout(grid, NULL, (Vec2){0, 0}, (Vec2){96, 48}));
    UiInteraction interaction = {0};
    UiNotices notices = {0};
    Rect viewport = {0, 0, 96, 48};
    bool consumed;
    UiInputFrame frame = {.viewport = viewport, .pointer = {8, 10}, .pointer_present = true,
                          .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, grid, frame, split_lookup, grid, &notices, &consumed) && consumed);
    CHECK(!ui_item_selected(grid, 0));
    CHECK(!ui_set_scroll(grid, (Vec2){0, 44}));
    CHECK(!ui_layout(grid, NULL, (Vec2){0, 0}, (Vec2){96, 48}));
    frame.pointer_pressed = frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, grid, frame, split_lookup, grid, &notices, &consumed) && consumed);
    CHECK(!ui_item_selected(grid, 0) && !ui_item_selected(grid, 6) && notices.count == 0);
    frame = (UiInputFrame){.viewport = viewport, .right = true};
    CHECK(!ui_update(&interaction, grid, frame, split_lookup, grid, &notices, &consumed) && consumed);
    frame = (UiInputFrame){.viewport = viewport, .toggle_item = true};
    CHECK(!ui_update(&interaction, grid, frame, split_lookup, grid, &notices, &consumed) && consumed);
    CHECK(ui_item_selected(grid, 2) && notices.count == 1);
    const UiNotice *events = ui_notice_items(&notices);
    int64_t id;
    CHECK(value_as_integer(events[0].argument, &id) && id == 102);
    frame = (UiInputFrame){.viewport = viewport, .activate = true};
    CHECK(!ui_update(&interaction, grid, frame, split_lookup, grid, &notices, &consumed) && consumed);
    events = ui_notice_items(&notices);
    CHECK(ui_item_selected(grid, 2) && notices.count == 2 && value_as_integer(events[1].argument, &id) && id == 102 &&
          object_handle_equal(events[1].signal, (ObjectHandle){3, 1}));

    UiItemSpec temp = items[2];
    items[2] = items[110];
    items[110] = temp;
    CHECK(!ui_set_items(grid, items, 120, (Vec2){32, 22}, true));
    CHECK(!ui_item_selected(grid, 2) && ui_item_selected(grid, 110) && ui_item_id(grid, 110) == 102);
    UiItemSpec duplicate = items[2];
    items[110] = duplicate;
    CHECK(ui_set_items(grid, items, 120, (Vec2){32, 22}, true));
    CHECK(ui_item_count(grid) == 120 && ui_item_selected(grid, 110));
    frame = (UiInputFrame){.viewport = viewport, .end = true};
    CHECK(!ui_layout(grid, NULL, (Vec2){0, 0}, (Vec2){96, 48}));
    CHECK(!ui_update(&interaction, grid, frame, split_lookup, grid, &notices, &consumed) && consumed);
    CHECK(!ui_layout(grid, NULL, (Vec2){0, 0}, (Vec2){96, 48}));
    CHECK(ui_scroll(grid).y == 832);
    ui_discard_notices(&notices);
    ui_destroy(grid);
    return 0;
}

static int tree_input(void)
{
    UiNode *tree = NULL;
    CHECK(!ui_create(UI_TREEVIEW, (Text){0}, (Text){0}, ui_default_style(UI_TREEVIEW), 0, &tree));
    ui_set_handle(tree, (ObjectHandle){1, 1});
    const UiItemSpec items[] = {
        {.id = 3, .parent = 2, .has_parent = true},
        {.id = 1},
        {.id = 2, .parent = 1, .has_parent = true},
        {.id = 4},
        {.id = 5, .parent = 1, .has_parent = true, .disabled = true},
    };
    CHECK(!ui_set_items(tree, items, 5, (Vec2){96, 20}, false));
    ui_set_signal(tree, UI_EVENT_CHANGED, (ObjectHandle){2, 1});
    ui_set_signal(tree, UI_EVENT_ACTIVATED, (ObjectHandle){3, 1});
    ui_set_signal(tree, UI_EVENT_EXPANSION_CHANGED, (ObjectHandle){4, 1});
    CHECK(!ui_layout(tree, NULL, (Vec2){0, 0}, (Vec2){160, 66}));

    UiInteraction interaction = {0};
    UiNotices notices = {0};
    Rect viewport = {0, 0, 160, 66};
    bool consumed, expanded;
    UiInputFrame frame = {.viewport = viewport, .pointer = {8, 10}, .pointer_present = true,
                          .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, tree, frame, split_lookup, tree, &notices, &consumed) && consumed);
    CHECK(notices.count == 0 && !ui_item_selected(tree, 1));
    frame.pointer_pressed = frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, tree, frame, split_lookup, tree, &notices, &consumed) && consumed);
    CHECK(!ui_item_expanded(tree, 1, &expanded) && expanded && notices.count == 1 && !ui_item_selected(tree, 1));
    const UiNotice *events = ui_notice_items(&notices);
    int64_t id;
    CHECK(value_as_integer(events[0].argument, &id) && id == 1 &&
          object_handle_equal(events[0].signal, (ObjectHandle){4, 1}));

    frame = (UiInputFrame){.viewport = viewport, .right = true};
    CHECK(!ui_layout(tree, NULL, (Vec2){0, 0}, (Vec2){160, 66}));
    CHECK(!ui_update(&interaction, tree, frame, split_lookup, tree, &notices, &consumed) && consumed);
    CHECK(ui_item_selected(tree, 2));
    CHECK(!ui_update(&interaction, tree, frame, split_lookup, tree, &notices, &consumed) && consumed);
    CHECK(!ui_item_expanded(tree, 2, &expanded) && expanded);
    CHECK(!ui_layout(tree, NULL, (Vec2){0, 0}, (Vec2){160, 66}));
    frame = (UiInputFrame){.viewport = viewport, .down = true};
    CHECK(!ui_update(&interaction, tree, frame, split_lookup, tree, &notices, &consumed) && consumed);
    CHECK(ui_item_selected(tree, 0));

    bool changed;
    CHECK(!ui_set_item_expanded(tree, 1, false, &changed) && changed);
    CHECK(ui_item_selected(tree, 0) && !ui_item_selected(tree, 1));
    CHECK(!ui_layout(tree, NULL, (Vec2){0, 0}, (Vec2){160, 66}));
    frame = (UiInputFrame){.viewport = viewport, .activate = true};
    CHECK(!ui_update(&interaction, tree, frame, split_lookup, tree, &notices, &consumed) && consumed);
    events = ui_notice_items(&notices);
    CHECK(ui_item_selected(tree, 1) && notices.count == 6 &&
          object_handle_equal(events[5].signal, (ObjectHandle){3, 1}) &&
          value_as_integer(events[5].argument, &id) && id == 1);

    CHECK(!ui_move_tree_item(tree, 4, 2, UI_TREE_INSIDE));
    CHECK(!ui_move_tree_item(tree, 3, 4, UI_TREE_BEFORE));
    CHECK(!ui_move_tree_item(tree, 3, 4, UI_TREE_AFTER));
    CHECK(ui_move_tree_item(tree, 1, 3, UI_TREE_INSIDE));
    const int64_t order[] = {1, 2, 4, 3, 5};
    size_t cursor = ui_next_item(tree, SIZE_MAX);
    for (size_t i = 0; i < 5; ++i) {
        CHECK(ui_item_id(tree, cursor) == order[i]);
        cursor = ui_next_item(tree, cursor);
    }
    CHECK(cursor == SIZE_MAX);
    const UiItemSpec cyclic[] = {{.id = 1, .parent = 2, .has_parent = true}, {.id = 2, .parent = 1, .has_parent = true}};
    const UiItemSpec orphan[] = {{.id = 1, .parent = 2, .has_parent = true}};
    CHECK(ui_set_items(tree, cyclic, 2, (Vec2){96, 20}, false));
    CHECK(ui_set_items(tree, orphan, 1, (Vec2){96, 20}, false));
    CHECK(ui_item_count(tree) == 5 && ui_item_selected(tree, 1));
    ui_discard_notices(&notices);
    ui_destroy(tree);
    return 0;
}

static UiNode *overlay_lookup(void *context, ObjectHandle handle)
{
    UiNode **nodes = context;
    for (size_t i = 0; i < 8; ++i)
        if (nodes[i] && object_handle_equal(ui_handle(nodes[i]), handle)) return nodes[i];
    return NULL;
}

static int overlay_input(void)
{
    enum { ROOT, BEFORE, DIALOG, BODY, FIELD, BUTTON, POPUP, OPTION, COUNT };
    UiNode *nodes[COUNT] = {0};
    const UiKind kinds[COUNT] = {UI_PANEL, UI_BUTTON, UI_DIALOG, UI_VBOX, UI_TEXTBOX, UI_BUTTON, UI_POPUP, UI_OPTIONBUTTON};
    FontStore store = {0};
    Font *font = NULL;
    CHECK(!font_default(&store, &font));
    for (size_t i = 0; i < COUNT; ++i) {
        CHECK(!ui_create(kinds[i], (Text){0}, (Text){0}, ui_default_style(kinds[i]), 0, &nodes[i]));
        ui_set_handle(nodes[i], (ObjectHandle){(uint32_t)i + 1, 1});
    }
    const Text choices[] = {text_from_cstr("A"), text_from_cstr("B")};
    CHECK(!ui_set_options(nodes[OPTION], choices, 2, 0));
    CHECK(!ui_enable_dropdown(nodes[OPTION]));
    CHECK(ui_reserve_children(nodes[ROOT], 2) && ui_reserve_children(nodes[DIALOG], 2) &&
          ui_reserve_children(nodes[BODY], 2) && ui_reserve_children(nodes[POPUP], 1));
    ui_attach(nodes[ROOT], nodes[BEFORE]);
    ui_attach(nodes[ROOT], nodes[DIALOG]);
    ui_attach(nodes[DIALOG], nodes[BODY]);
    ui_attach(nodes[BODY], nodes[FIELD]);
    ui_attach(nodes[BODY], nodes[BUTTON]);
    ui_attach(nodes[DIALOG], nodes[POPUP]);
    ui_attach(nodes[POPUP], nodes[OPTION]);
    Rect viewport = {0, 0, 250, 180};
    CHECK(!ui_layout(nodes[ROOT], font, (Vec2){0, 0}, (Vec2){250, 180}));
    CHECK(!ui_focusable(nodes[FIELD]));
    UiInteraction interaction = {.root = ui_handle(nodes[ROOT]), .focused = ui_handle(nodes[BEFORE])};
    UiNotices notices = {0};
    bool consumed;
    CHECK(!ui_open_overlay(&interaction, nodes[DIALOG], overlay_lookup, nodes, &notices));
    CHECK(!ui_layout_overlay(nodes[DIALOG], font, viewport));
    CHECK(ui_overlay_open(nodes[DIALOG]) && ui_focusable(nodes[FIELD]));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[FIELD])));
    CHECK(!ui_focus_allowed(&interaction, nodes[BEFORE], overlay_lookup, nodes));
    UiInputFrame frame = {.viewport = viewport, .next = true};
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[BUTTON])));
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[FIELD])));

    CHECK(!ui_open_overlay(&interaction, nodes[POPUP], overlay_lookup, nodes, &notices));
    CHECK(!ui_layout_overlay(nodes[POPUP], font, viewport));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[OPTION])));
    frame = (UiInputFrame){.viewport = viewport, .activate = true};
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 3 && interaction.overlays[2].transient &&
          object_handle_equal(interaction.overlays[2].node, ui_handle(nodes[OPTION])));
    frame = (UiInputFrame){.viewport = viewport, .cancel = true};
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 2 && ui_overlay_open(nodes[POPUP]));
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(nodes[POPUP]) && ui_overlay_open(nodes[DIALOG]));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[FIELD])));

    CHECK(!ui_open_overlay(&interaction, nodes[POPUP], overlay_lookup, nodes, &notices));
    CHECK(!ui_layout_overlay(nodes[POPUP], font, viewport));
    frame = (UiInputFrame){.viewport = viewport, .activate = true};
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 3);
    UiStyle option_style = ui_style(nodes[OPTION]);
    option_style.visible = false;
    CHECK(!ui_set_style(nodes[OPTION], option_style, 0));
    frame.activate = false;
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed));
    CHECK(interaction.overlay_count == 2 && ui_overlay_open(nodes[POPUP]));
    option_style.visible = true;
    CHECK(!ui_set_style(nodes[OPTION], option_style, 0));
    CHECK(!ui_change_focus(&interaction, nodes[OPTION], overlay_lookup, nodes, &notices));
    frame.activate = true;
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(interaction.overlay_count == 3);
    CHECK(!ui_close_overlay(&interaction, nodes[POPUP], overlay_lookup, nodes, &notices));
    CHECK(interaction.overlay_count == 1 && ui_overlay_open(nodes[DIALOG]));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[FIELD])));

    frame = (UiInputFrame){.viewport = viewport, .pointer = {3, 3}, .pointer_present = true,
                           .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.pressed.generation && object_handle_equal(interaction.focused, ui_handle(nodes[FIELD])));
    Rect bounds = ui_bounds(nodes[DIALOG]);
    frame.pointer = (Vec2){bounds.x + bounds.width - 13, bounds.y + 12};
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_overlay_open(nodes[DIALOG]));
    frame.pointer_down = frame.pointer_pressed = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(nodes[DIALOG]) && object_handle_equal(interaction.focused, ui_handle(nodes[BEFORE])));

    CHECK(!ui_open_overlay(&interaction, nodes[DIALOG], overlay_lookup, nodes, &notices));
    frame.pointer_pressed = true;
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(nodes[DIALOG]) && !interaction.overlay_capture.node.generation);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[BEFORE])));

    CHECK(!ui_open_overlay(&interaction, nodes[DIALOG], overlay_lookup, nodes, &notices));
    CHECK(!ui_open_overlay(&interaction, nodes[POPUP], overlay_lookup, nodes, &notices));
    CHECK(!ui_trigger(&interaction, nodes[OPTION], overlay_lookup, nodes, &notices));
    CHECK(interaction.overlay_count == 3);
    ui_destroy(nodes[DIALOG]);
    nodes[DIALOG] = NULL;
    frame = (UiInputFrame){.viewport = viewport};
    CHECK(!ui_update(&interaction, nodes[ROOT], frame, overlay_lookup, nodes, &notices, &consumed));
    CHECK(!interaction.overlay_count && object_handle_equal(interaction.focused, ui_handle(nodes[BEFORE])));
    ui_discard_notices(&notices);
    ui_dispose_interaction(&interaction);
    for (size_t i = COUNT; i-- > 0;) ui_destroy(nodes[i]);
    font_destroy(font);
    font_store_destroy(&store);
    return 0;
}

static int window_input(void)
{
    enum { ROOT, BEFORE, FIRST, FIRST_FIELD, SECOND, SECOND_FIELD, POPUP, COUNT };
    const UiKind kinds[] = {UI_PANEL, UI_BUTTON, UI_WINDOW, UI_TEXTBOX, UI_WINDOW, UI_TEXTBOX, UI_POPUP};
    UiNode *nodes[8] = {0};
    FontStore store = {0};
    Font *font = NULL;
    CHECK(!font_default(&store, &font));
    for (size_t i = 0; i < COUNT; ++i) {
        CHECK(!ui_create(kinds[i], (Text){0}, (Text){0}, ui_default_style(kinds[i]), 0, &nodes[i]));
        ui_set_handle(nodes[i], (ObjectHandle){(uint32_t)i + 1, 1});
    }
    UiNode *root = nodes[ROOT], *first = nodes[FIRST], *second = nodes[SECOND];
    CHECK(ui_reserve_children(root, 3) && ui_reserve_children(first, 2) && ui_reserve_children(second, 1));
    ui_attach(root, nodes[BEFORE]);
    ui_attach(root, first);
    ui_attach(root, second);
    ui_attach(first, nodes[FIRST_FIELD]);
    ui_attach(first, nodes[POPUP]);
    ui_attach(second, nodes[SECOND_FIELD]);
    UiStyle style = ui_default_style(UI_WINDOW);
    style.size = (Vec2){120, 90};
    style.minimum = (Vec2){105, 62};
    style.offset = (Vec2){12, 12};
    UiLayoutOptions options = ui_layout_options(first);
    options.maximum = (Vec2){150, 112};
    CHECK(!ui_configure_layout(first, style, UI_STYLE_SIZE | UI_STYLE_MINIMUM, options));
    style.size = (Vec2){130, 95};
    style.offset = (Vec2){65, 45};
    CHECK(!ui_set_style(second, style, UI_STYLE_SIZE));
    ui_set_window_resizable(second, false);

    Rect viewport = {0, 0, 250, 180};
    CHECK(!ui_layout(root, font, (Vec2){0, 0}, (Vec2){250, 180}));
    UiInteraction interaction = {.root = ui_handle(root), .focused = ui_handle(nodes[BEFORE])};
    UiNotices notices = {0};
    bool consumed;
    CHECK(!ui_open_overlay(&interaction, first, overlay_lookup, nodes, &notices));
    CHECK(!ui_open_overlay(&interaction, second, overlay_lookup, nodes, &notices));
    CHECK(!ui_layout_overlay(first, font, viewport) && !ui_layout_overlay(second, font, viewport));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[SECOND_FIELD])));

    UiInputFrame frame = {.viewport = viewport, .pointer = {36, 24}, .pointer_present = true,
                          .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.overlays[1].node, ui_handle(first)));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[FIRST_FIELD])));
    frame.pointer_pressed = false;
    frame.pointer = (Vec2){91, 56};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_layout_overlay(first, font, viewport));
    Rect box = ui_bounds(first);
    CHECK(box.x == 67 && box.y == 44 && box.width == 120 && box.height == 90);
    frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);

    frame = (UiInputFrame){.viewport = viewport, .pointer = {box.x + box.width - 4, box.y + box.height - 4},
                           .pointer_present = true, .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    frame.pointer_pressed = false;
    frame.pointer = (Vec2){300, 230};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_layout_overlay(first, font, viewport));
    box = ui_bounds(first);
    CHECK(box.x == 67 && box.y == 44 && box.width == 150 && box.height == 112);
    frame.pointer = (Vec2){2, 2};
    frame.pointer_down = false;
    frame.pointer_released = true;
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_layout_overlay(first, font, viewport));
    box = ui_bounds(first);
    CHECK(box.x == 67 && box.y == 44 && box.width == 105 && box.height == 62);

    frame = (UiInputFrame){.viewport = viewport, .pointer = {191, 136}, .pointer_present = true,
                           .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.overlays[1].node, ui_handle(second)));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[SECOND_FIELD])));
    frame.pointer_pressed = false;
    frame.pointer = (Vec2){230, 171};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed));
    CHECK(!ui_layout_overlay(second, font, viewport));
    box = ui_bounds(second);
    CHECK(box.width == 130 && box.height == 95);

    CHECK(!ui_close_overlay(&interaction, first, overlay_lookup, nodes, &notices));
    CHECK(!ui_overlay_open(first) && ui_overlay_open(second) && interaction.overlay_count == 1);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[SECOND_FIELD])));
    CHECK(!ui_close_overlay(&interaction, second, overlay_lookup, nodes, &notices));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[BEFORE])));
    CHECK(!ui_open_overlay(&interaction, first, overlay_lookup, nodes, &notices));
    CHECK(!ui_open_overlay(&interaction, nodes[POPUP], overlay_lookup, nodes, &notices));
    CHECK(!ui_configure_overlay(second, true, false));
    CHECK(!ui_open_overlay(&interaction, second, overlay_lookup, nodes, &notices));
    CHECK(!ui_focus_allowed(&interaction, nodes[FIRST_FIELD], overlay_lookup, nodes));
    frame = (UiInputFrame){.viewport = viewport, .pointer = {3, 3}, .pointer_present = true,
                           .pointer_down = true, .pointer_pressed = true};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.pressed.generation && object_handle_equal(interaction.focused, ui_handle(nodes[SECOND_FIELD])));
    ui_destroy(first);
    nodes[FIRST] = NULL;
    frame = (UiInputFrame){.viewport = viewport};
    CHECK(!ui_update(&interaction, root, frame, overlay_lookup, nodes, &notices, &consumed));
    CHECK(!ui_overlay_open(nodes[POPUP]) && ui_overlay_open(second) && interaction.overlay_count == 1);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[SECOND_FIELD])));

    ui_discard_notices(&notices);
    ui_dispose_interaction(&interaction);
    for (size_t i = COUNT; i-- > 0;) ui_destroy(nodes[i]);
    font_destroy(font);
    font_store_destroy(&store);
    return 0;
}

enum MenuNode {
    MENU_ROOT, MENU_BACKGROUND, MENU_BAR, MENU_FILE, MENU_EDIT, MENU_FILE_POPUP, MENU_EDIT_POPUP,
    MENU_DISABLED, MENU_SEPARATOR, MENU_RECENT, MENU_QUIT, MENU_RECENT_POPUP, MENU_PROJECT, MENU_UNDO, MENU_NODES,
};

static UiNode *menu_lookup(void *context, ObjectHandle handle)
{
    UiNode **nodes = context;
    if (!handle.index || handle.index > MENU_NODES) return NULL;
    UiNode *node = nodes[handle.index - 1];
    return node && object_handle_equal(ui_handle(node), handle) ? node : NULL;
}

static Vec2 control_center(UiNode *node)
{
    Rect bounds = ui_bounds(node);
    return (Vec2){bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5};
}

static int menu_input(void)
{
    const UiKind kinds[] = {UI_PANEL, UI_BUTTON, UI_MENUBAR, UI_MENUITEM, UI_MENUITEM, UI_POPUPMENU, UI_POPUPMENU,
                            UI_MENUITEM, UI_HSEPARATOR, UI_MENUITEM, UI_MENUITEM, UI_POPUPMENU, UI_MENUITEM, UI_MENUITEM};
    const char *labels[] = {"", "Scan", "", "File", "Edit", "", "", "Unavailable", "", "Recent", "Quit", "", "Project", "Undo"};
    const unsigned parents[] = {0, MENU_ROOT, MENU_ROOT, MENU_BAR, MENU_BAR, MENU_FILE, MENU_EDIT,
                                MENU_FILE_POPUP, MENU_FILE_POPUP, MENU_FILE_POPUP, MENU_FILE_POPUP, MENU_RECENT,
                                MENU_RECENT_POPUP, MENU_EDIT_POPUP};
    UiNode *nodes[MENU_NODES] = {0};
    FontStore store = {0};
    Font *font = NULL;
    CHECK(!font_default(&store, &font));
    for (size_t i = 0; i < MENU_NODES; ++i) {
        UiStyle style = ui_default_style(kinds[i]);
        if (i == MENU_BAR) style.offset.x = 180;
        if (i == MENU_DISABLED) style.enabled = false;
        CHECK(!ui_create(kinds[i], (Text){0}, text_from_cstr(labels[i]), style, 0, &nodes[i]));
        ui_set_handle(nodes[i], (ObjectHandle){(uint32_t)i + 1, 1});
        if (i != MENU_ROOT) {
            UiNode *parent = nodes[parents[i]];
            CHECK(ui_accepts_child(parent, nodes[i]) && ui_reserve_children(parent, ui_child_count(parent) + 1));
            ui_attach(parent, nodes[i]);
        }
    }
    UiNode *root = nodes[MENU_ROOT], *file = nodes[MENU_FILE_POPUP], *edit = nodes[MENU_EDIT_POPUP];
    UiNode *recent = nodes[MENU_RECENT_POPUP];
    ObjectHandle chosen = {100, 1}, background = {101, 1}, disabled = {102, 1};
    ui_set_signal(nodes[MENU_PROJECT], UI_EVENT_PRESSED, chosen);
    ui_set_signal(nodes[MENU_QUIT], UI_EVENT_PRESSED, chosen);
    ui_set_signal(nodes[MENU_BACKGROUND], UI_EVENT_PRESSED, background);
    ui_set_signal(nodes[MENU_DISABLED], UI_EVENT_PRESSED, disabled);
    Rect viewport = {0, 0, 320, 172};
    CHECK(!ui_layout(root, font, (Vec2){0, 0}, (Vec2){viewport.width, viewport.height}));
    UiInteraction interaction = {.root = ui_handle(root), .focused = ui_handle(nodes[MENU_FILE])};
    UiNotices notices = {0};
    bool consumed;

    UiInputFrame frame = {.viewport = viewport, .down = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_overlay_open(file) && object_handle_equal(interaction.focused, ui_handle(nodes[MENU_RECENT])));
    CHECK(!ui_layout_overlay(file, font, viewport));
    CHECK(ui_bounds(file).y >= ui_bounds(nodes[MENU_FILE]).y + ui_bounds(nodes[MENU_FILE]).height);

    // A keyboard move owns this input batch, including its simultaneous release.
    frame = (UiInputFrame){.viewport = viewport, .pointer = control_center(nodes[MENU_QUIT]),
                           .pointer_present = true, .pointer_pressed = true, .pointer_down = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.pressed, ui_handle(nodes[MENU_QUIT])));
    frame.pointer_pressed = frame.pointer_down = false;
    frame.pointer_released = frame.up = true;
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.pressed.generation && ui_overlay_open(file) && notices.count == 0);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[MENU_RECENT])));

    // A cropped viewport can contain the logical point while excluding the native pointer.
    frame.pointer_released = frame.up = false;
    frame.pointer_outside = true;
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed));
    CHECK(!interaction.hovered.generation && interaction.pointer_outside && ui_overlay_open(file));
    frame.pointer_outside = false;
    frame.pointer = control_center(nodes[MENU_RECENT]);
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed));
    CHECK(ui_overlay_open(recent) && !ui_layout_overlay(recent, font, viewport));
    frame.pointer = control_center(nodes[MENU_QUIT]);
    frame.pointer_outside = true;
    frame.pointer_pressed = frame.pointer_released = true;
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(file) && !ui_overlay_open(recent) && notices.count == 0);
    CHECK(!ui_open_overlay(&interaction, file, menu_lookup, nodes, &notices));
    CHECK(!ui_layout_overlay(file, font, viewport));
    frame = (UiInputFrame){.viewport = viewport, .down = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[MENU_QUIT])));
    frame = (UiInputFrame){.viewport = viewport, .up = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[MENU_RECENT])));
    frame = (UiInputFrame){.viewport = viewport, .right = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_overlay_open(recent) && object_handle_equal(interaction.focused, ui_handle(nodes[MENU_PROJECT])));
    CHECK(!ui_layout_overlay(recent, font, viewport));
    CHECK(ui_bounds(recent).x + ui_bounds(recent).width <= ui_bounds(file).x);
    frame = (UiInputFrame){.viewport = viewport, .left = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(recent) && ui_overlay_open(file));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[MENU_RECENT])));
    frame = (UiInputFrame){.viewport = viewport, .right = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    frame = (UiInputFrame){.viewport = viewport, .cancel = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(recent) && ui_overlay_open(file));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[MENU_RECENT])));

    frame = (UiInputFrame){.viewport = viewport, .end = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    frame = (UiInputFrame){.viewport = viewport, .right = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(file) && ui_overlay_open(edit) && object_handle_equal(interaction.focused, ui_handle(nodes[MENU_UNDO])));
    frame = (UiInputFrame){.viewport = viewport, .next = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(edit) && object_handle_equal(interaction.focused, ui_handle(nodes[MENU_BACKGROUND])));

    frame = (UiInputFrame){.viewport = viewport, .pointer = control_center(nodes[MENU_FILE]), .pointer_present = true,
                           .pointer_pressed = true, .pointer_released = true, .pointer_touch = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_overlay_open(file) && !ui_overlay_open(edit));
    CHECK(!ui_layout_overlay(file, font, viewport));
    frame.pointer = control_center(nodes[MENU_DISABLED]);
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(ui_overlay_open(file) && notices.count == 0);
    frame.pointer_pressed = frame.pointer_released = frame.pointer_touch = false;
    frame.pointer = control_center(nodes[MENU_FILE]);
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed));
    frame.pointer = control_center(nodes[MENU_EDIT]);
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed));
    CHECK(ui_overlay_open(edit) && !ui_overlay_open(file));
    CHECK(!ui_layout_overlay(edit, font, viewport));
    frame.pointer = control_center(nodes[MENU_FILE]);
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed));
    CHECK(ui_overlay_open(file) && !ui_overlay_open(edit));
    CHECK(!ui_layout_overlay(file, font, viewport));
    frame.pointer = control_center(nodes[MENU_RECENT]);
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed));
    CHECK(ui_overlay_open(recent) && !ui_layout_overlay(recent, font, viewport));
    frame.pointer = control_center(nodes[MENU_PROJECT]);
    frame.pointer_pressed = frame.pointer_released = true;
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_overlay_open(recent) && !ui_overlay_open(file) && notices.count == 1);
    CHECK(object_handle_equal(ui_notice_items(&notices)[0].signal, chosen));
    CHECK(object_handle_equal(interaction.focused, ui_handle(nodes[MENU_FILE])));

    CHECK(!ui_open_overlay(&interaction, file, menu_lookup, nodes, &notices));
    CHECK(!ui_open_overlay(&interaction, recent, menu_lookup, nodes, &notices));
    frame.pointer = control_center(nodes[MENU_BACKGROUND]);
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!interaction.overlay_count && notices.count == 1);
    CHECK(!ui_open_overlay(&interaction, file, menu_lookup, nodes, &notices));
    viewport.height = 78;
    CHECK(!ui_layout_overlay(file, font, viewport));
    frame = (UiInputFrame){.viewport = viewport, .end = true};
    CHECK(!ui_update(&interaction, root, frame, menu_lookup, nodes, &notices, &consumed) && consumed);
    CHECK(!ui_layout_overlay(file, font, viewport));
    CHECK(ui_scroll(file).y > 0 && ui_bounds(nodes[MENU_QUIT]).y + ui_bounds(nodes[MENU_QUIT]).height <= viewport.height);

    ui_discard_notices(&notices);
    ui_dispose_interaction(&interaction);
    for (size_t i = MENU_NODES; i-- > 0;) ui_destroy(nodes[i]);
    font_destroy(font);
    font_store_destroy(&store);
    return 0;
}

static void poll_input(Input *input)
{
    input_begin_frame(input);
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        input_handle_event(input, window_id, &event);
    }
}

static bool read_key(Input *input, InputQuery query, bool expected)
{
    bool actual;
    return !input_key(input, text_from_cstr("A"), query, &actual) && actual == expected;
}

static bool read_mouse(Input *input, InputQuery query, bool expected)
{
    bool actual;
    return !input_mouse_button(input, text_from_cstr("left"), query, &actual) && actual == expected;
}

static bool read_action(Input *input, InputActionKey key, InputQuery query, double expected)
{
    double actual;
    return !input_action(input, key, query, &actual) && actual == expected;
}

static int portable_modifier_keys(void)
{
    static const struct {
        SDL_Scancode code;
        const char *name, *platform_name, *binding;
    } cases[] = {
        {SDL_SCANCODE_LALT, "Left Alt", "Left Option", "key:Left Alt"},
        {SDL_SCANCODE_RALT, "Right Alt", "Right Option", "key:Right Alt"},
        {SDL_SCANCODE_LGUI, "Left GUI", "Left Windows", "key:Left GUI"},
        {SDL_SCANCODE_RGUI, "Right GUI", "Right Windows", "key:Right GUI"},
    };
    Input *input = NULL;
    CHECK(input_create(&input));
    InputActionKey action = {text_from_cstr("shortcut"), text_from_cstr("gameplay"), 1};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        SDL_Scancode code = cases[i].code;
        const char *original = SDL_GetScancodeName(code);
        CHECK(SDL_SetScancodeName(code, cases[i].platform_name));
        Text binding = text_from_cstr(cases[i].binding);
        CHECK(!input_bind(input, action, &binding, 1, 0.5, 0.2));
        CHECK(!input_capture_control(input, 1, 0.6));
        SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = window_id, .scancode = code}};
        CHECK(!input_handle_event(input, window_id, &key));
        bool down;
        CHECK(!input_key(input, text_from_cstr(cases[i].name), INPUT_DOWN, &down) && down);
        CHECK(!input_key(input, text_from_cstr(cases[i].platform_name), INPUT_DOWN, &down) && down);
        CHECK(read_action(input, action, INPUT_DOWN, 1));
        CHECK(text_equal(input_captured_control(input), binding));
        CHECK(text_equal(input_control_name(CONTROL_KEY, code), text_from_cstr(cases[i].name)));
        key.type = SDL_EVENT_KEY_UP;
        CHECK(!input_handle_event(input, window_id, &key));
        CHECK(read_action(input, action, INPUT_DOWN, 0));
        CHECK(SDL_SetScancodeName(code, original));
    }
    input_destroy(input);
    return 0;
}

static int trace_roundtrip(void)
{
    InputTrace trace = {0};
    CHECK(!input_trace_open(&trace, "record.inp", NULL));
    CHECK(!input_trace_begin(&trace, 50));
    SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = window_id, .scancode = SDL_SCANCODE_A}};
    SDL_Event button = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .windowID = window_id, .button = SDL_BUTTON_LEFT}};
    SDL_Event text = {.text = {.type = SDL_EVENT_TEXT_INPUT, .windowID = window_id, .text = "caf\xc3\xa9"}};
    CHECK(!input_trace_event(&trace, window_id, &key));
    CHECK(!input_trace_event(&trace, window_id, &button));
    CHECK(!input_trace_event(&trace, window_id, &text));
    SDL_Event editing = {.edit = {.type = SDL_EVENT_TEXT_EDITING, .windowID = window_id,
                                  .text = "\xe6\xa3\xae", .start = 0, .length = -1}};
    CHECK(!input_trace_event(&trace, window_id, &editing) && trace.bytes.data[8] == 2);
    key.key.scancode = SDL_SCANCODE_RETURN;
    CHECK(!input_trace_event(&trace, window_id, &key));
    CHECK(!input_trace_end(&trace, true, (Vec2){71.5, 24}, (Vec2){2, -5}, (Vec2){0.25, 1}));
    input_trace_duration(&trace, 4000000);
    CHECK(!input_trace_begin(&trace, 20000050));
    SDL_Event focus = {.window = {.type = SDL_EVENT_WINDOW_FOCUS_LOST, .windowID = window_id}};
    CHECK(!input_trace_event(&trace, window_id, &focus));
    CHECK(!input_trace_end(&trace, true, (Vec2){71.5, 24}, (Vec2){0}, (Vec2){0}));

    Input *input = NULL;
    CHECK(input_create(&input));
    input_track_edits(input, true);
    trace.mode = INPUT_TRACE_REPLAY;
    trace.offset = 12;
    CHECK(!input_trace_replay(&trace, input) && trace.duration == 4000000);
    CHECK(trace.has_position && trace.position.x == 71.5 && trace.position.y == 24);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_mouse(input, INPUT_PRESSED, true) && !input_pointer_canceled(input));
    CHECK(input_mouse_delta(input).x == 2 && input_mouse_delta(input).y == -5);
    CHECK(input_mouse_wheel(input).x == 0.25 && text_equal(input_text(input), text_from_cstr("caf\xc3\xa9")));
    int64_t start, length;
    Text composition = input_text_editing(input, &start, &length);
    CHECK(text_equal(composition, text_from_cstr("\xe6\xa3\xae")) && start == 0 && length == -1);
    size_t edit_count;
    Text committed;
    const InputEditEvent *edits = input_edit_events(input, &edit_count, &committed);
    CHECK(edit_count == 1 && edits[0].length == committed.length);
    input_begin_frame(input);
    CHECK(!input_trace_replay(&trace, input) && trace.duration == 20000000);
    CHECK(read_key(input, INPUT_RELEASED, true) && read_mouse(input, INPUT_RELEASED, true));
    CHECK(input_pointer_canceled(input));
    CHECK(!input_text_editing(input, &start, &length).length && start == -1 && length == -1);
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_key(input, INPUT_RELEASED, true));
    CHECK(input_mouse_delta(input).y == -5 && input_pointer_canceled(input));
    input_end_fixed(input);
    input_begin_fixed(input);
    CHECK(!input_pointer_canceled(input));
    input_end_fixed(input);
    CHECK(!input_trace_replay(&trace, input) && trace.finished);
    input_destroy(input);
    input_trace_close(&trace);
    return 0;
}

int main(void)
{
    SDL_SetMainReady();
    CHECK(SDL_InitSubSystem(SDL_INIT_EVENTS));
    Input *input = NULL;
    CHECK(input_create(&input));
    CHECK(SDL_WasInit(SDL_INIT_VIDEO) == 0);
    InputActionKey jump = {text_from_cstr("jump"), text_from_cstr("gameplay"), 1};
    Text mixed[] = {text_from_cstr("key:A"), text_from_cstr("mouse:left")};
    CHECK(!input_bind(input, jump, mixed, sizeof mixed / sizeof *mixed, 0.5, 0.2));

    SDL_Event key = {.key = {.type = SDL_EVENT_KEY_DOWN, .windowID = window_id, .scancode = SDL_SCANCODE_A}};
    SDL_Event button = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .windowID = window_id, .button = SDL_BUTTON_LEFT}};
    SDL_Event motion = {.motion = {.type = SDL_EVENT_MOUSE_MOTION, .windowID = window_id, .xrel = 6, .yrel = -4}};
    SDL_Event wheel = {.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .windowID = window_id, .x = 0.5f, .y = -3.0f,
                                 .direction = SDL_MOUSEWHEEL_FLIPPED}};
    SDL_Event another = key;
    another.key.windowID = window_id + 1;
    another.key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key) && SDL_PushEvent(&button) && SDL_PushEvent(&motion) && SDL_PushEvent(&wheel));
    CHECK(SDL_PushEvent(&another));
    poll_input(input);
    CHECK(read_key(input, INPUT_DOWN, true) && read_key(input, INPUT_PRESSED, true));
    CHECK(read_mouse(input, INPUT_DOWN, true) && read_mouse(input, INPUT_PRESSED, true));
    CHECK(read_action(input, jump, INPUT_DOWN, 1) && read_action(input, jump, INPUT_PRESSED, 1));
    CHECK(input_mouse_delta(input).x == 6 && input_mouse_delta(input).y == -4);
    CHECK(input_mouse_wheel(input).x == -0.5 && input_mouse_wheel(input).y == 3.0);

    key.key.repeat = true;
    motion.motion.xrel = 2;
    wheel.wheel.which = SDL_TOUCH_MOUSEID;
    CHECK(SDL_PushEvent(&key) && SDL_PushEvent(&motion) && SDL_PushEvent(&wheel));
    poll_input(input);
    CHECK(read_key(input, INPUT_DOWN, true) && read_key(input, INPUT_PRESSED, false));
    CHECK(input_mouse_wheel(input).y == 0);
    CHECK(input_mouse_delta(input).x == 2);
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_mouse(input, INPUT_PRESSED, true));
    CHECK(read_action(input, jump, INPUT_PRESSED, 1));
    CHECK(input_mouse_delta(input).x == 8 && input_mouse_delta(input).y == -8);
    CHECK(input_mouse_wheel(input).y == 3);
    input_end_fixed(input);
    CHECK(input_mouse_delta(input).x == 2 && read_key(input, INPUT_PRESSED, false));
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, false) && read_mouse(input, INPUT_PRESSED, false));
    CHECK(read_action(input, jump, INPUT_PRESSED, 0));
    CHECK(input_mouse_delta(input).x == 0 && input_mouse_wheel(input).y == 0);
    input_end_fixed(input);

    SDL_Event lost = {.window = {.type = SDL_EVENT_WINDOW_FOCUS_LOST, .windowID = window_id}};
    CHECK(SDL_PushEvent(&lost));
    poll_input(input);
    CHECK(read_key(input, INPUT_DOWN, false) && read_key(input, INPUT_RELEASED, true));
    CHECK(read_mouse(input, INPUT_DOWN, false) && read_mouse(input, INPUT_RELEASED, true));
    CHECK(input_pointer_canceled(input));
    CHECK(read_action(input, jump, INPUT_DOWN, 0) && read_action(input, jump, INPUT_RELEASED, 1));
    key.key.repeat = false;
    CHECK(SDL_PushEvent(&key));
    key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_key(input, INPUT_RELEASED, true) && read_key(input, INPUT_DOWN, false));
    CHECK(!input_pointer_canceled(input));
    input_begin_fixed(input);
    CHECK(read_key(input, INPUT_PRESSED, true) && read_key(input, INPUT_RELEASED, true));
    input_end_fixed(input);

    InputActionKey menu = {text_from_cstr("accept"), text_from_cstr("ui"), 0};
    CHECK(!input_bind(input, menu, mixed, 1, 0.5, 0.2));
    CHECK(!input_context_enable(input, menu.context, false));
    key.type = SDL_EVENT_KEY_DOWN;
    CHECK(SDL_PushEvent(&key) && SDL_PushEvent(&button));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 1) && read_action(input, menu, INPUT_DOWN, 0));
    key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 1) && read_action(input, jump, INPUT_RELEASED, 0));
    key.type = SDL_EVENT_KEY_DOWN;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(!input_context_enable(input, menu.context, true));
    CHECK(read_action(input, menu, INPUT_DOWN, 1) && read_action(input, menu, INPUT_PRESSED, 1));
    Text rebound = text_from_cstr("key:B");
    CHECK(!input_bind(input, jump, &rebound, 1, 0.5, 0.2));
    CHECK(read_action(input, jump, INPUT_DOWN, 0) && read_action(input, jump, INPUT_RELEASED, 1));
    Text bad = text_from_cstr("axis:leftx");
    CHECK(input_bind(input, jump, &bad, 1, 0.5, 0.2));
    const Text *names;
    size_t binding_count;
    CHECK(!input_bindings(input, jump, &names, &binding_count) && binding_count == 1 && text_equal(names[0], rebound));
    key.key.scancode = SDL_SCANCODE_B;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 1));
    CHECK(!input_unbind(input, jump));
    CHECK(read_action(input, jump, INPUT_DOWN, 0));

    input_track_fixed(input, true);
    SDL_Event composing = {.edit = {.type = SDL_EVENT_TEXT_EDITING, .windowID = window_id,
                                    .text = "\xe6\xa3\xae", .start = 0, .length = 1}};
    CHECK(SDL_PushEvent(&composing));
    poll_input(input);
    int64_t start, length;
    Text text = input_text_editing(input, &start, &length);
    CHECK(text_equal(text, text_from_cstr("\xe6\xa3\xae")) && start == 0 && length == 1);
    SDL_Event committed = {.text = {.type = SDL_EVENT_TEXT_INPUT, .windowID = window_id, .text = "\xc3\xa9"}};
    CHECK(SDL_PushEvent(&committed));
    committed.text.text = "\xf0\x9f\x8c\x8a";
    CHECK(SDL_PushEvent(&committed));
    poll_input(input);
    Text expected = text_from_cstr("\xc3\xa9\xf0\x9f\x8c\x8a");
    CHECK(text_equal(input_text(input), expected));
    text = input_text_editing(input, &start, &length);
    CHECK(!text.length && start == -1 && length == -1);
    poll_input(input);
    CHECK(!input_text(input).length);
    input_begin_fixed(input);
    CHECK(text_equal(input_text(input), expected));
    input_end_fixed(input);
    input_begin_fixed(input);
    CHECK(!input_text(input).length);
    input_end_fixed(input);

    Viewport viewport;
    CHECK(viewport_set(&viewport, 320, 180, 640, 480, VIEWPORT_FIT));
    SDL_TouchFingerEvent finger = {.type = SDL_EVENT_FINGER_DOWN, .touchID = 1, .fingerID = 2, .x = 0.25f,
                                  .y = 0.5f, .pressure = 0.8f, .windowID = window_id};
    CHECK(!input_handle_touch(input, &finger, &viewport));
    InputTouch first = input_touch_at(input, 0);
    CHECK(first.kind == INPUT_TOUCH_DOWN && first.position.x == 80 && first.position.y == 90);
    finger.touchID = 3;
    CHECK(!input_handle_touch(input, &finger, &viewport));
    CHECK(input_touch_count(input) == 2 && input_touch_at(input, 1).id != first.id);
    finger.type = SDL_EVENT_FINGER_MOTION;
    finger.touchID = 1;
    finger.x = 0.375f;
    finger.dx = 0.125f;
    CHECK(!input_handle_touch(input, &finger, &viewport));
    InputTouch moved = input_touch_at(input, 0);
    CHECK(moved.id == first.id && moved.kind == INPUT_TOUCH_MOVE && moved.position.x == 120 && moved.delta.x == 40);
    finger.type = SDL_EVENT_FINGER_UP;
    CHECK(!input_handle_touch(input, &finger, &viewport));
    CHECK(input_touch_count(input) == 1);
    finger.type = SDL_EVENT_FINGER_DOWN;
    finger.touchID = SDL_MOUSE_TOUCHID;
    CHECK(!input_handle_touch(input, &finger, &viewport) && input_touch_count(input) == 1);
    CHECK(!input_window_closed(input) && input_touch_count(input) == 0);
    size_t changes;
    const InputTouch *events = input_touch_changes(input, &changes);
    CHECK(changes == 5 && events[2].kind == INPUT_TOUCH_MOVE && events[3].kind == INPUT_TOUCH_UP &&
          events[4].kind == INPUT_TOUCH_CANCEL && events[4].pressure == 0);
    input_begin_fixed(input);
    events = input_touch_changes(input, &changes);
    CHECK(changes == 5 && events[0].id == first.id);
    input_end_fixed(input);
    input_begin_fixed(input);
    input_touch_changes(input, &changes);
    CHECK(changes == 0);
    input_end_fixed(input);

    CHECK(!input_capture_control(input, 1, 0.6));
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.scancode = SDL_SCANCODE_D;
    key.key.repeat = true;
    CHECK(!input_handle_event(input, window_id, &key));
    CHECK(!input_captured_control(input).length);
    key.key.repeat = false;
    CHECK(!input_handle_event(input, window_id, &key));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("key:D")));
    key.key.scancode = SDL_SCANCODE_E;
    CHECK(!input_handle_event(input, window_id, &key));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("key:D")));
    input_cancel_capture(input);
    CHECK(!input_captured_control(input).length);

    CHECK(!input_capture_control(input, 1, 0.6));
    button.button.button = SDL_BUTTON_RIGHT;
    button.button.which = SDL_TOUCH_MOUSEID;
    CHECK(!input_handle_event(input, window_id, &button) && !input_captured_control(input).length);
    button.button.which = 0;
    CHECK(!input_handle_event(input, window_id, &button));
    CHECK(text_equal(input_captured_control(input), text_from_cstr("mouse:right")));
    input_cancel_capture(input);

    Text tap_control = text_from_cstr("key:F8");
    CHECK(!input_bind(input, jump, &tap_control, 1, 0.8, 0.4));
    CHECK(!input_capture_defaults(input));
    key.key.scancode = SDL_SCANCODE_F8;
    CHECK(SDL_PushEvent(&key));
    key.type = SDL_EVENT_KEY_UP;
    CHECK(SDL_PushEvent(&key));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_PRESSED, 1) && read_action(input, jump, INPUT_RELEASED, 1));
    poll_input(input);
    CHECK(read_action(input, jump, INPUT_PRESSED, 0) && read_action(input, jump, INPUT_RELEASED, 0));
    CHECK(!input_rebind(input, jump, 1, text_from_cstr("key:F9")));
    CHECK(!input_restore_defaults(input));
    input_begin_fixed(input);
    CHECK(read_action(input, jump, INPUT_DOWN, 0));
    CHECK(read_action(input, jump, INPUT_PRESSED, 1) && read_action(input, jump, INPUT_RELEASED, 1));
    input_end_fixed(input);
    input_begin_fixed(input);
    CHECK(read_action(input, jump, INPUT_PRESSED, 0) && read_action(input, jump, INPUT_RELEASED, 0));
    input_end_fixed(input);
    CHECK(!input_bindings(input, jump, &names, &binding_count) && binding_count == 1 && text_equal(names[0], tap_control));
    for (size_t i = 0; i < input_binding_count(input); ++i) {
        InputBinding binding = input_binding_at(input, i);
        if (text_equal(binding.key.action, jump.action)) {
            CHECK(binding.threshold == 0.8 && binding.deadzone == 0.4);
        }
    }
    CHECK(SDL_WasInit(SDL_INIT_VIDEO) == 0);
    input_destroy(input);
    CHECK(!portable_modifier_keys());
    CHECK(!trace_roundtrip());
    CHECK(!split_drag());
    CHECK(!signed_layer_input());
    CHECK(!tab_input());
    CHECK(!range_input());
    CHECK(!choice_popup_input());
    CHECK(!color_picker_input());
    CHECK(!color_picker_modes_input());
    CHECK(!collection_input());
    CHECK(!tree_input());
    CHECK(!overlay_input());
    CHECK(!window_input());
    CHECK(!menu_input());
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    return 0;
}
