#include "ui_blueprint.h"
#include "binary.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "UI blueprint check failed at line %d: %s\n", __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static void check_error(const char *actual, const char *expected)
{
    if (!actual || strcmp(actual, expected) != 0) {
        fprintf(stderr, "expected UI blueprint error '%s', received '%s'\n", expected, actual ? actual : "(success)");
        exit(EXIT_FAILURE);
    }
}

static void seal(FileBytes *file)
{
    size_t size = file->count - 20;
    binary_store_word(file->data + 12, 4, true, size);
    binary_store_word(file->data + 16, 4, true, crc32(0, file->data + 20, (uInt)size));
}

static void test_mutations(FileBytes *file)
{
    for (size_t i = 20; i < file->count; ++i) {
        uint8_t original = file->data[i];
        for (unsigned bit = 0; bit < 8; ++bit) {
            file->data[i] = (uint8_t)(original ^ (1u << bit));
            seal(file);
            UiBlueprint loaded;
            if (ui_blueprint_decode(file, &loaded)) continue;
            FileBytes rewritten;
            CHECK(!ui_blueprint_encode(&loaded, &rewritten));
            CHECK(rewritten.count == file->count && memcmp(rewritten.data, file->data, file->count) == 0);
            free(rewritten.data);
            ui_blueprint_destroy(&loaded);
        }
        file->data[i] = original;
    }
    seal(file);
}

static void test_corruption(void)
{
    UiBlueprintNode root = {.kind = UI_PANEL, .parent = UI_BLUEPRINT_NONE};
    UiBlueprint definition = {.nodes = &root, .node_count = 1}, result;
    FileBytes file, damaged;
    CHECK(!ui_blueprint_encode(&definition, &file));
    static const uint8_t body[] = {0, 0, 0, 1, 0, UI_PANEL, UI_BLUEPRINT_CHILD, 0, 0, 0, 0};
    CHECK(file.count == 20 + sizeof body && memcmp(file.data, "BLITUI\0", 8) == 0);
    CHECK(memcmp(file.data + 20, body, sizeof body) == 0);
    damaged = file;
    for (size_t i = 0; i < file.count; ++i) {
        damaged.count = i;
        CHECK(ui_blueprint_decode(&damaged, &result));
    }
    damaged = file;
    damaged.data[8] = 2;
    check_error(ui_blueprint_decode(&damaged, &result), "unsupported UI blueprint version");
    damaged.data[8] = 1;
    damaged.data[10] = 1;
    check_error(ui_blueprint_decode(&damaged, &result), "unsupported UI blueprint flags");
    damaged.data[10] = 0;
    damaged.data[25] = UI_ALL;
    check_error(ui_blueprint_decode(&damaged, &result), "UI blueprint checksum mismatch");
    seal(&damaged);
    check_error(ui_blueprint_decode(&damaged, &result), "invalid UI blueprint control or relationship");
    damaged.data[25] = UI_PANEL;
    damaged.data[23] = 127;
    seal(&damaged);
    check_error(ui_blueprint_decode(&damaged, &result), "UI blueprint section count is out of bounds");
    damaged.data[23] = 1;
    damaged.data[20] = 128;
    seal(&damaged);
    check_error(ui_blueprint_decode(&damaged, &result), "invalid UI blueprint index");
    damaged.data[20] = 0;
    damaged.data[27] = 1;
    seal(&damaged);
    check_error(ui_blueprint_decode(&damaged, &result), "UI blueprint must start with its root control");
    damaged.data[27] = 0;
    damaged.count--;
    seal(&damaged);
    CHECK(ui_blueprint_decode(&damaged, &result));
    free(file.data);
}

static void test_round_trip(void)
{
    Text strings[] = {
        {"alpha", 5}, {"assets/card.ui", 14}, {"assets/type.ttf", 15}, {"assets/ui.png", 13},
        {"assets/ui.uitheme", 17}, {"credits", 7}, {"zeta", 4}, {"日本語", sizeof "日本語" - 1},
    };
    UiBlueprintResource resources[] = {
        {UI_BLUEPRINT_IMAGE, 3, {7, 12, 32, 40}, true},
        {.kind = UI_BLUEPRINT_FONT, .path = 2},
        {.kind = UI_BLUEPRINT_THEME, .path = 4},
    };
    UiBlueprintPatch patches[] = {{0, {{0, 0, 12, 16}, {3, 4, 3, 4}, PATCH_NINE, PATCH_TILE, PATCH_NONE}}};
    UiBlueprintNode nodes[] = {
        {UI_PANEL, UI_BLUEPRINT_CHILD, UI_BLUEPRINT_NONE, 0, 2},
        {UI_LABEL, UI_BLUEPRINT_CHILD, 0, 2, 3},
        {UI_NINEPATCH, UI_BLUEPRINT_CHILD, 0, 5, 1},
        {UI_OPTIONBUTTON, UI_BLUEPRINT_CHILD, 0, 6, 2},
        {UI_TREEVIEW, UI_BLUEPRINT_CHILD, 0, 8, 2},
        {UI_PANEL, UI_BLUEPRINT_ITEM_TEMPLATE, 4, 10, 0},
        {UI_LABEL, UI_BLUEPRINT_CHILD, 5, 10, 0},
        {UI_TOOLTIP, UI_BLUEPRINT_TOOLTIP, 0, 10, 0},
        {UI_LABEL, UI_BLUEPRINT_CHILD, 7, 10, 0},
    };
    uint32_t choices[] = {0, 6};
    UiBlueprintItem items[] = {
        {INT64_MIN, 0, UI_BLUEPRINT_NONE, false, true},
        {INT64_MAX, 7, 0, true, false},
    };
    UiBlueprintProperty properties[] = {
        {.id = UI_PROP_ENABLED, .as.value = {.kind = VALUE_BOOL, .as.boolean = true}},
        {.id = UI_PROP_THEME, .as.index = 2},
        {.id = UI_PROP_SIZE, .as.value = {.kind = VALUE_VEC2, .as.vec2 = {-1, 24}}},
        {.id = UI_PROP_TEXT, .as.index = 7},
        {.id = UI_PROP_FONT, .as.index = 1},
        {.id = UI_PROP_PATCH, .as.index = 0},
        {.id = UI_PROP_CHOICES, .as.list = {2, {.choices = choices}}},
        {.id = UI_PROP_SELECTED, .as.value = {.kind = VALUE_INT, .as.integer = 1}},
        {.id = UI_PROP_ITEMS, .as.list = {2, {.items = items}}},
        {.id = UI_PROP_ITEM_SIZE, .as.value = {.kind = VALUE_VEC2, .as.vec2 = {0, 28}}},
    };
    UiBlueprintReference refs[] = {{0, 8}, {5, 1}};
    UiBlueprintComponent components[] = {{1, 1}};
    UiBlueprint definition = {
        .strings = strings, .string_count = 8,
        .resources = resources, .resource_count = 3,
        .patches = patches, .patch_count = 1,
        .nodes = nodes, .node_count = 9,
        .properties = properties, .property_count = 10,
        .refs = refs, .ref_count = 2,
        .components = components, .component_count = 1,
    };
    FileBytes file, second;
    UiBlueprint loaded;
    CHECK(!ui_blueprint_encode(&definition, &file));
    CHECK(!ui_blueprint_decode(&file, &loaded));
    CHECK(!ui_blueprint_encode(&loaded, &second));
    CHECK(second.count == file.count && memcmp(second.data, file.data, file.count) == 0);
    test_mutations(&file);
    free(file.data);
    free(second.data);
    CHECK(loaded.node_count == 9 && loaded.property_count == 10 && loaded.nodes[5].parent == 4);
    CHECK(loaded.resources[0].region.width == 32 && loaded.patches[0].patch.borders[1] == 4);
    CHECK(loaded.properties[6].as.list.choices[1] == 6);
    CHECK(loaded.properties[8].as.list.items[0].id == INT64_MIN);
    CHECK(loaded.properties[8].as.list.items[1].id == INT64_MAX);
    CHECK(text_equal(loaded.strings[7], text_from_cstr("日本語")));
    CHECK(text_equal(loaded.strings[loaded.components[0].path], text_from_cstr("assets/card.ui")));
    CHECK(ui_blueprint_reference(&loaded, text_from_cstr("alpha")) == 8);
    CHECK(ui_blueprint_reference(&loaded, text_from_cstr("credits")) == 1);
    CHECK(ui_blueprint_reference(&loaded, text_from_cstr("credit")) == UI_BLUEPRINT_NONE);
    ui_blueprint_destroy(&loaded);
    CHECK(!loaded.nodes && !loaded.node_count);

    refs[0].node = 6;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint exposed reference must identify a concrete node");
    refs[0].node = 8;
    strings[0] = text_from_cstr("and");
    check_error(ui_blueprint_encode(&definition, &file),
                "UI blueprint exposed reference must be a valid Blit identifier of at most 128 bytes");
    strings[0] = text_from_cstr("alpha");
    strings[1] = text_from_cstr("assets/../a.ui");
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint resource path must be project relative");
    strings[1] = text_from_cstr("assets/card.ui");
    properties[2].as.value.as.vec2.x = NAN;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint coordinates and numbers must be finite");
    properties[2].as.value.as.vec2.x = -2;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint property value is out of range");
    properties[2].as.value.as.vec2.x = -1;
    nodes[1].kind = UI_IMAGE;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint property does not apply to its control");
    nodes[1].kind = UI_LABEL;
    nodes[0].kind = UI_MENUBAR;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint parent cannot contain this child");
    nodes[0].kind = UI_PANEL;
    items[1].parent = 1;
    check_error(ui_blueprint_encode(&definition, &file), "invalid UI blueprint item parent or state");
}

int main(void)
{
    test_corruption();
    test_round_trip();
    return 0;
}
