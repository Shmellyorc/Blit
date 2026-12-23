#include "ui_blueprint.h"
#include "ui_contract.h"
#include "json.h"
#include "ui_blueprint_runtime.h"
#include "ui_internal.h"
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
    damaged.data[8] = UI_BLUEPRINT_VERSION + 1;
    check_error(ui_blueprint_decode(&damaged, &result), "unsupported UI blueprint version");
    damaged.data[8] = 2;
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

static void test_legacy_scope(void)
{
    uint8_t legacy[] = {
        'B', 'L', 'I', 'T', 'U', 'I', 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        1, 4, 'n', 'o', 'd', 'e', 0, 0, 1, 0, UI_PANEL, UI_BLUEPRINT_CHILD, 0, 0, 1, 0, 0, 0,
    };
    FileBytes input = {.data = legacy, .count = sizeof legacy};
    FileBytes converted;
    UiBlueprint definition = {0}, current = {0};
    seal(&input);
    CHECK(!ui_blueprint_decode(&input, &definition));
    const UiBlueprintReference *ref = ui_blueprint_reference(&definition, 0, text_from_cstr("node"));
    CHECK(ref && ref->node == 0 && !ref->inherited);
    CHECK(!ui_blueprint_encode(&definition, &converted));
    CHECK(converted.data[8] == 2);
    CHECK(!ui_blueprint_decode(&converted, &current));
    ref = ui_blueprint_reference(&current, 0, text_from_cstr("node"));
    CHECK(ref && ref->node == 0 && !ref->inherited);
    ui_blueprint_destroy(&current);
    ui_blueprint_destroy(&definition);
    free(converted.data);
}

static Value parse_contract(Heap *heap, const char *json)
{
    Value value;
    size_t offset;
    CHECK(!json_parse(heap, text_from_cstr(json), 0, (AllocationSite){0}, &value, &offset));
    return value;
}

static void test_contract_values(void)
{
    Heap schema = {0}, runtime = {0};
    Value contract = parse_contract(&schema,
        "{\"enums\":[{\"id\":\"e1\",\"name\":\"Kind\",\"values\":[{\"id\":\"m1\",\"name\":\"RED\"},"
        "{\"id\":\"m2\",\"name\":\"GREEN\"}]}],"
        "\"dictionaries\":[{\"id\":\"d1\",\"name\":\"Item\",\"fields\":["
        "{\"id\":\"f1\",\"name\":\"name\",\"type\":\"string\",\"default\":\"Apple\"},"
        "{\"id\":\"f2\",\"name\":\"kind\",\"type\":\"enum\",\"definition\":\"e1\",\"default\":\"m1\"}]}],"
        "\"properties\":[{\"id\":\"p1\",\"name\":\"items\",\"type\":\"dict\",\"definition\":\"d1\","
        "\"array\":true,\"default\":[{}]}]}");
    StringBuilder detail = {0};
    CHECK(!ui_contract_validate(&schema, contract, &detail));
    Value properties = ui_contract_field(&schema, contract, "properties");
    Value property = ui_contract_find_name(&schema, properties, text_from_cstr("items"));
    UiContractContext context = {.schema_heap = &schema, .contract = contract, .output_heap = &runtime};
    Value first, second, item;
    Value defaults = ui_contract_field(&schema, property, "default");
    CHECK(!ui_contract_copy_value(context, property, &schema, defaults, &first));
    CHECK(!ui_contract_copy_value(context, property, &schema, defaults, &second));
    CHECK(heap_array_get(&runtime, first, 0, &item) == HEAP_OK);
    CHECK(text_equal(value_string_text(ui_contract_field(&runtime, item, "name")), text_from_cstr("Apple")));
    CHECK(heap_dict_set(&runtime, item, value_string(text_from_cstr("name")), value_string(text_from_cstr("Pear")), TYPE_ANY) == HEAP_OK);
    CHECK(heap_array_get(&runtime, second, 0, &item) == HEAP_OK);
    CHECK(text_equal(value_string_text(ui_contract_field(&runtime, item, "name")), text_from_cstr("Apple")));
    Value invalid = parse_contract(&runtime, "[{\"kind\":\"unknown\"}]"), result;
    CHECK(ui_contract_copy_value(context, property, &runtime, invalid, &result));
    FileBytes bytes = {0};
    CHECK(!ui_contract_encode(&schema, contract, &bytes));
    CHECK(!ui_contract_decode(&bytes, &runtime, 0, (AllocationSite){0}, &result));
    CHECK(!ui_contract_validate(&runtime, result, &detail));
    free(bytes.data);
    Value duplicate = parse_contract(&schema, "{\"properties\":[{\"id\":\"x\",\"name\":\"a\","
        "\"type\":\"number\",\"default\":1},{\"id\":\"x\",\"name\":\"b\",\"type\":\"number\",\"default\":2}]}");
    CHECK(ui_contract_validate(&schema, duplicate, &detail));
    heap_destroy(&runtime);
    heap_destroy(&schema);
    string_builder_destroy(&detail);
}

static void test_contract_metadata(void)
{
    UiBlueprintNode root = {.kind = UI_PANEL, .parent = UI_BLUEPRINT_NONE};
    uint8_t bytes[] = {0, 1, 2, 255};
    FileBytes blob = {.data = bytes, .count = sizeof bytes};
    UiBlueprintMetadata records[] = {
        {.node = 0, .kind = UI_BLUEPRINT_CONTRACT, .blob = 0},
        {.node = 0, .kind = UI_BLUEPRINT_BINDINGS, .blob = 0},
    };
    UiBlueprint definition = {.nodes = &root, .node_count = 1, .blobs = &blob, .blob_count = 1,
        .metadata = records, .metadata_count = 2};
    FileBytes file, rewritten;
    UiBlueprint decoded = {0};
    CHECK(!ui_blueprint_encode(&definition, &file));
    CHECK(file.data[8] == 3);
    CHECK(!ui_blueprint_decode(&file, &decoded));
    const FileBytes *contract = ui_blueprint_metadata(&decoded, 0, UI_BLUEPRINT_CONTRACT);
    CHECK(contract && contract->count == sizeof bytes && !memcmp(contract->data, bytes, sizeof bytes));
    CHECK(ui_blueprint_metadata(&decoded, 0, UI_BLUEPRINT_BINDINGS) == contract);
    CHECK(!ui_blueprint_metadata(&decoded, 0, UI_BLUEPRINT_OVERRIDES));
    CHECK(!ui_blueprint_encode(&decoded, &rewritten));
    CHECK(rewritten.count == file.count && !memcmp(rewritten.data, file.data, file.count));
    ui_blueprint_destroy(&decoded);
    free(rewritten.data);
    free(file.data);
    records[1].kind = UI_BLUEPRINT_CONTRACT;
    CHECK(ui_blueprint_encode(&definition, &file));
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
        {0, 0, UI_BLUEPRINT_NONE, false, true},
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
    UiBlueprintReference refs[] = {{.name = 0, .node = 8}, {.name = 5, .node = 1}, {.name = 5, .node = 6, .scope = 5}};
    UiBlueprintComponent components[] = {{.node = 1, .path = 1}};
    UiBlueprint definition = {
        .strings = strings, .string_count = 8,
        .resources = resources, .resource_count = 3,
        .patches = patches, .patch_count = 1,
        .nodes = nodes, .node_count = 9,
        .properties = properties, .property_count = 10,
        .refs = refs, .ref_count = 3,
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
    CHECK(loaded.properties[8].as.list.items[0].id == 0);
    CHECK(loaded.properties[8].as.list.items[1].id == INT64_MAX);
    CHECK(text_equal(loaded.strings[7], text_from_cstr("日本語")));
    CHECK(text_equal(loaded.strings[loaded.components[0].path], text_from_cstr("assets/card.ui")));
    const UiBlueprintReference *alpha = ui_blueprint_reference(&loaded, 0, text_from_cstr("alpha"));
    const UiBlueprintReference *credits = ui_blueprint_reference(&loaded, 0, text_from_cstr("credits"));
    const UiBlueprintReference *template = ui_blueprint_reference(&loaded, 5, text_from_cstr("credits"));
    CHECK(alpha && alpha->node == 8);
    CHECK(credits && credits->node == 1);
    CHECK(template && template->node == 6);
    CHECK(!ui_blueprint_reference(&loaded, 0, text_from_cstr("credit")));
    ui_blueprint_destroy(&loaded);
    CHECK(!loaded.nodes && !loaded.node_count);

    refs[0].node = 6;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint exposed reference must identify a concrete node in its scope");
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
    CHECK(!ui_blueprint_encode(&definition, &file));
    free(file.data);
    nodes[0].kind = UI_HSPLIT;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint parent cannot contain this child");
    nodes[0].kind = UI_PANEL;
    items[1].parent = 1;
    check_error(ui_blueprint_encode(&definition, &file), "invalid UI blueprint item parent or state");
    items[1].parent = 0;
    items[0].parent = 1;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint item hierarchy contains a parent cycle");
}

static void test_prepared_collections(void)
{
    Text strings[] = {{"", 0}, {"Shared caption", sizeof "Shared caption" - 1}};
    UiBlueprintItem flat[] = {
        {30, 1, UI_BLUEPRINT_NONE, false, false}, {10, 1, UI_BLUEPRINT_NONE, false, false},
        {20, 0, UI_BLUEPRINT_NONE, false, false},
    };
    UiBlueprintItem branches[] = {
        {40, 1, 2, false, false}, {70, 0, UI_BLUEPRINT_NONE, true, false},
        {50, 1, UI_BLUEPRINT_NONE, false, true},
    };
    UiBlueprintNode nodes[] = {
        {UI_VBOX, UI_BLUEPRINT_CHILD, UI_BLUEPRINT_NONE, 0, 0},
        {UI_LISTVIEW, UI_BLUEPRINT_CHILD, 0, 0, 2},
        {UI_TREEVIEW, UI_BLUEPRINT_CHILD, 0, 2, 1},
    };
    UiBlueprintProperty properties[] = {
        {.id = UI_PROP_ITEMS, .as.list = {3, {.items = flat}}},
        {.id = UI_PROP_VIRTUALIZED, .as.value = {.kind = VALUE_BOOL, .as.boolean = false}},
        {.id = UI_PROP_ITEMS, .as.list = {3, {.items = branches}}},
    };
    const UiBlueprint blueprint = {
        .strings = strings, .string_count = 2, .nodes = nodes, .node_count = 3,
        .properties = properties, .property_count = 3,
    };
    FileBytes file;
    CHECK(!ui_blueprint_encode(&blueprint, &file));
    Vfs vfs = {0};
    UiAssets assets = {.vfs = &vfs};
    UiPreparedBlueprint *prepared;
    char detail[UI_BLUEPRINT_ERROR_BYTES];
    CHECK(!ui_blueprint_prepare_bytes(assets, &file, &prepared, detail));
    free(file.data);

    Heap heap = {0};
    UiBlueprintInstanceContext context = {.heap = &heap, .frame = 1};
    Value first, second;
    CHECK(!ui_blueprint_instantiate(prepared, context, &first, detail));
    CHECK(!ui_blueprint_instantiate(prepared, context, &second, detail));
    ui_blueprint_release(prepared);
    UiNode *a = heap_ui_node(&heap, first.as.object.handle);
    UiNode *b = heap_ui_node(&heap, second.as.object.handle);
    UiNode *list_a = ui_child(a, 0), *tree_a = ui_child(a, 1);
    UiNode *list_b = ui_child(b, 0), *tree_b = ui_child(b, 1);
    CHECK(list_a && tree_a && list_b && tree_b);
    CHECK(!ui_items_virtualized(list_a) && !ui_items_virtualized(list_b) && ui_items_virtualized(tree_a));
    UiCollection *collection_a = ui_collection(list_a), *collection_b = ui_collection(list_b);
    UiCollection *hierarchy_a = ui_collection(tree_a), *hierarchy_b = ui_collection(tree_b);
    CHECK(collection_a->items != collection_b->items && collection_a->by_id != collection_b->by_id);
    CHECK(hierarchy_a->tree->links != hierarchy_b->tree->links);
    const char *shared = collection_a->items[0].text.data;
    CHECK(shared == collection_a->items[1].text.data && shared == collection_b->items[0].text.data);
    CHECK(shared == hierarchy_a->items[0].text.data && shared == hierarchy_b->items[0].text.data);
    CHECK(ui_collection_row(hierarchy_a, 0) == 2 && ui_collection_row(hierarchy_b, 0) == 2);

    bool changed, disabled = true;
    const Text edited = text_from_cstr("Edited caption");
    CHECK(!ui_select_item(list_a, 30, true, &changed) && changed);
    CHECK(!ui_set_item(list_a, 30, &edited, &disabled, &changed) && changed);
    CHECK(text_equal(collection_a->items[0].text, edited));
    CHECK(collection_b->items[0].text.data == shared && !collection_b->items[0].disabled && !collection_b->items[0].selected);
    CHECK(!ui_collection_move(list_a, 10, list_a, (UiDropLocation){.placement = UI_TREE_AFTER}));
    CHECK(ui_collection_item_index(list_a, 10) == 2 && ui_collection_item_index(list_b, 10) == 1);
    CHECK(!ui_set_item_expanded(tree_a, 50, false, &changed) && changed);
    CHECK(ui_collection_visible_count(hierarchy_a) == 2 && ui_collection_visible_count(hierarchy_b) == 3);
    CHECK(!ui_move_tree_item(tree_a, 40, 70, UI_TREE_BEFORE));
    CHECK(ui_collection_index(hierarchy_a, 0) == 0 && ui_collection_index(hierarchy_b, 0) == 1);

    Value detached;
    CHECK(heap_ui_detach(&heap, second, heap_ui_ref(list_b), 1, &detached) == HEAP_OK);
    CHECK(heap_free(&heap, second) == HEAP_OK && heap_free(&heap, first) == HEAP_OK);
    CHECK(text_equal(collection_b->items[0].text, text_from_cstr("Shared caption")));
    CHECK(!ui_set_item(list_b, 10, &edited, NULL, &changed));
    CHECK(text_equal(collection_b->items[1].text, edited));
    CHECK(heap_free(&heap, detached) == HEAP_OK);
    heap_destroy(&heap);

    flat[1].id = flat[0].id;
    CHECK(!ui_blueprint_encode(&blueprint, &file));
    check_error(ui_blueprint_prepare_bytes(assets, &file, &prepared, detail),
                "node 1 (LISTVIEW): collection item IDs must be unique");
    free(file.data);
}

static void test_theme_edit_layout(void)
{
    Text variation = text_from_cstr("emphasis");
    UiBlueprintProperty properties[] = {
        {.id = UI_PROP_VARIATION, .as.index = 0}, {.id = UI_PROP_VARIATION, .as.index = 0},
    };
    UiBlueprintNode nodes[] = {
        {UI_VBOX, UI_BLUEPRINT_CHILD, UI_BLUEPRINT_NONE, 0, 0},
        {UI_HBOX, UI_BLUEPRINT_CHILD, 0, 0, 0},
        {UI_PANEL, UI_BLUEPRINT_CHILD, 1, 0, 1},
        {UI_PANEL, UI_BLUEPRINT_CHILD, 1, 1, 0},
        {UI_HBOX, UI_BLUEPRINT_CHILD, 0, 1, 0},
        {UI_PANEL, UI_BLUEPRINT_CHILD, 4, 1, 0},
        {UI_TOOLTIP, UI_BLUEPRINT_TOOLTIP, 4, 1, 0},
        {UI_PANEL, UI_BLUEPRINT_CHILD, 6, 1, 1},
    };
    UiBlueprint blueprint = {
        .strings = &variation, .string_count = 1, .nodes = nodes, .node_count = 8,
        .properties = properties, .property_count = 2,
    };
    FileBytes file;
    Vfs vfs = {0};
    UiPreparedBlueprint *prepared;
    char detail[UI_BLUEPRINT_ERROR_BYTES];
    CHECK(!ui_blueprint_encode(&blueprint, &file));
    CHECK(!ui_blueprint_prepare_bytes((UiAssets){.vfs = &vfs}, &file, &prepared, detail));
    free(file.data);
    Heap heap = {0};
    Value value;
    UiBlueprintInstanceContext context = {.heap = &heap, .frame = 1};
    CHECK(!ui_blueprint_instantiate(prepared, context, &value, detail));
    ui_blueprint_release(prepared);

    UiNode *root = heap_ui_node(&heap, value.as.object.handle);
    UiNode *branch = ui_child(root, 0), *quiet = ui_child(root, 1);
    UiNode *selected = ui_child(branch, 0), *next = ui_child(branch, 1);
    UiNode *tip = ui_tooltip(quiet), *tip_content = ui_child(tip, 0);
    UiThemeResource *theme = ui_theme_create();
    CHECK(theme);
    UiThemeStyle style = {.style = ui_default_style(UI_PANEL), .fields = UI_STYLE_SIZE};
    style.style.size = (Vec2){12, 8};
    CHECK(!ui_theme_set_style(theme, UI_PANEL, (Text){0}, &style));
    ui_set_theme_resource(root, theme);
    ui_set_theme_resource(branch, theme);
    Rect area = {0, 0, 120, 100};
    CHECK(!ui_layout(root, NULL, (Vec2){0}, (Vec2){area.width, area.height}));
    CHECK(!ui_layout_tooltip(tip, NULL, area, (Vec2){20, 20}));
    double next_x = ui_bounds(next).x;
    CHECK(ui_bounds(selected).width == 12 && ui_bounds(tip_content).width == 12);

    style.style.size.x = 18;
    CHECK(!ui_theme_set_style(theme, UI_PANEL, variation, &style));
    CHECK(root->measure_dirty && branch->measure_dirty && selected->measure_dirty);
    CHECK(!quiet->measure_dirty && !quiet->arrange_dirty && !next->measure_dirty && !next->arrange_dirty);
    CHECK(!ui_child(quiet, 0)->measure_dirty && tip->measure_dirty && tip_content->measure_dirty);
    CHECK(!ui_layout(root, NULL, (Vec2){0}, (Vec2){area.width, area.height}));
    CHECK(!ui_layout_tooltip(tip, NULL, area, (Vec2){20, 20}));
    CHECK(ui_bounds(selected).width == 18 && ui_bounds(next).x == next_x + 6);
    CHECK(ui_bounds(next).width == 12 && ui_bounds(tip_content).width == 18);

    UiTheme colors = {.defined = 1u << UI_BACKGROUND_COLOR, .colors = {[UI_BACKGROUND_COLOR] = 0x345678ff}};
    CHECK(!ui_theme_set_colors(theme, UI_PANEL, variation, &colors));
    CHECK(!root->measure_dirty && !selected->measure_dirty && !tip_content->measure_dirty);
    CHECK(selected->themed_colors.colors[UI_BACKGROUND_COLOR] == colors.colors[UI_BACKGROUND_COLOR]);
    CHECK(tip_content->themed_colors.defined == colors.defined && next->themed_colors.defined == 0);
    UiPartPaint paint = {.color = 0xa85933ff};
    CHECK(!ui_theme_set_part(theme, UI_PANEL, UI_PART_BACKGROUND, UI_PART_NORMAL, variation, &paint));
    const UiPartRule *rule = ui_part_rule(selected, UI_PART_BACKGROUND, UI_PART_NORMAL, UI_PART_NORMAL);
    CHECK(rule && rule->color == paint.color);
    CHECK(!ui_part_rule(next, UI_PART_BACKGROUND, UI_PART_NORMAL, UI_PART_NORMAL));
    CHECK(!ui_theme_set_part(theme, UI_PANEL, UI_PART_BACKGROUND, UI_PART_NORMAL, variation, NULL));
    CHECK(!selected->has_themed_parts && !tip_content->has_themed_parts && !root->measure_dirty);

    UiStyle authored = next->authored_style;
    authored.size = (Vec2){12, 8};
    CHECK(!ui_set_style(next, authored, UI_STYLE_SIZE));
    CHECK(!ui_set_variation(next, variation));
    CHECK(!ui_layout(root, NULL, (Vec2){0}, (Vec2){area.width, area.height}));
    style.style.size.x = 24;
    CHECK(!ui_theme_set_style(theme, UI_PANEL, variation, &style));
    CHECK(selected->measure_dirty && !next->measure_dirty && !next->arrange_dirty);
    CHECK(!ui_layout(root, NULL, (Vec2){0}, (Vec2){area.width, area.height}));
    CHECK(ui_bounds(selected).width == 24 && ui_bounds(next).width == 12);
    CHECK(!ui_theme_set_style(theme, UI_PANEL, variation, &(UiThemeStyle){.style = ui_default_style(UI_PANEL)}));
    CHECK(!root->measure_dirty && !selected->measure_dirty && !next->measure_dirty);

    CHECK(heap_free(&heap, value) == HEAP_OK);
    ui_theme_release(theme);
    heap_destroy(&heap);
}

static void test_large_collection_ids(void)
{
    enum { COUNT = 4096 };
    UiNode *node;
    CHECK(!ui_create(UI_LISTVIEW, (Text){0}, (Text){0}, ui_default_style(UI_LISTVIEW), 0, &node));
    UiItemSpec *items = calloc(COUNT, sizeof *items);
    CHECK(items);
    for (size_t i = 0; i < COUNT; ++i) {
        items[i].id = (int64_t)(((uint64_t)i * UINT64_C(0x5652759799bfa601)) & INT64_MAX);
    }
    CHECK(!ui_set_items(node, items, COUNT, (Vec2){20, 20}, false));
    for (size_t i = 0; i < COUNT; ++i) CHECK(ui_collection_item_index(node, items[i].id) == i);
    items[COUNT - 1].id = items[1].id;
    check_error(ui_set_items(node, items, COUNT, (Vec2){20, 20}, false), "collection item IDs must be unique");
    CHECK(ui_collection_item_index(node, items[1].id) == 1);
    free(items);
    ui_destroy(node);
}

static void test_text_runs(void)
{
    Text strings[] = {{"B", 1}, {"É", 2}};
    UiBlueprintTextRun runs[] = {{1, UINT32_C(0xff8811ff), true}, {0, 0, false}};
    UiBlueprintProperty properties[] = {
        {.id = UI_PROP_TEXT, .as.index = 0},
        {.id = UI_PROP_TEXT_RUNS, .as.list = {.count = 2, .runs = runs}},
    };
    UiBlueprintNode label = {.kind = UI_LABEL, .parent = UI_BLUEPRINT_NONE, .property_count = 1};
    UiBlueprint definition = {
        .strings = strings, .string_count = 2, .nodes = &label, .node_count = 1,
        .properties = properties + 1, .property_count = 1,
    };
    FileBytes file;
    CHECK(!ui_blueprint_encode(&definition, &file));
    const uint8_t payload[] = {UI_PROP_TEXT_RUNS, 2, 1, 1, 0xff, 0x11, 0x88, 0xff, 0, 0, 0, 0};
    size_t offset = file.count - sizeof payload;
    CHECK(memcmp(file.data + offset, payload, sizeof payload) == 0);
    test_mutations(&file);
    UiBlueprint loaded;
    file.data[offset + 3] = 2;
    seal(&file);
    check_error(ui_blueprint_decode(&file, &loaded), "invalid UI blueprint text run color flag");
    file.data[offset + 3] = 1;
    seal(&file);
    CHECK(!ui_blueprint_decode(&file, &loaded));
    CHECK(loaded.properties[0].as.list.runs[0].color == UINT32_C(0xff8811ff));
    CHECK(!loaded.properties[0].as.list.runs[1].colored);
    ui_blueprint_destroy(&loaded);
    file.data[8] = 1;
    check_error(ui_blueprint_decode(&file, &loaded), "unsupported UI blueprint list property");
    free(file.data);

    label.property_count = 2;
    definition.properties = properties;
    definition.property_count = 2;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint labels accept either text or text_runs");
    label.property_count = 1;
    definition.properties = properties + 1;
    definition.property_count = 1;
    char *long_caption = malloc(32769);
    CHECK(long_caption);
    memset(long_caption, 'B', 32769);
    strings[0] = (Text){long_caption, 32769};
    runs[0].text = 0;
    check_error(ui_blueprint_encode(&definition, &file), "UI blueprint label text exceeds 65536 bytes");
    free(long_caption);
}

static void write_fixture(const UiBlueprint *definition, const char *path)
{
    FileBytes file;
    const char *failure = ui_blueprint_encode(definition, &file);
    if (failure) fprintf(stderr, "%s\n", failure);
    CHECK(!failure);
    FileStream stream;
    CHECK(file_open(path, FILE_MODE_WRITE, &stream) == 0);
    CHECK(file_write(&stream, file.data, file.count) == 0);
    CHECK(file_close(&stream) == 0);
    free(file.data);
}

static void write_row_fixture(const char *path)
{
    Text caption = {"caption", 7};
    UiBlueprintNode node = {UI_LABEL, UI_BLUEPRINT_CHILD, UI_BLUEPRINT_NONE, 0, 1};
    UiBlueprintProperty name = {.id = UI_PROP_NAME, .as.index = 0};
    UiBlueprintReference ref = {.name = 0, .node = 0};
    UiBlueprint definition = {
        .strings = &caption, .string_count = 1, .nodes = &node, .node_count = 1, .properties = &name, .property_count = 1,
        .refs = &ref, .ref_count = 1,
    };
    write_fixture(&definition, path);
}

static void write_dialog_fixture(const char *path)
{
    Text location = {"transient", 9};
    UiBlueprintNode node = {UI_FILEDIALOG, UI_BLUEPRINT_CHILD, UI_BLUEPRINT_NONE, 0, 1};
    UiBlueprintProperty starting_folder = {.id = UI_PROP_LOCATION, .as.index = 0};
    UiBlueprint definition = {
        .strings = &location, .string_count = 1, .nodes = &node, .node_count = 1,
        .properties = &starting_folder, .property_count = 1,
    };
    write_fixture(&definition, path);
}

static void write_runtime_fixture(const char *path, bool invalid)
{
    const char *labels[] = {"assets/atlas.bmp", "assets/component.ui", "assets/face.ttf", "button", "caption",
                            "coins", "entry", "patch", "source", "tip", "tree", "value"};
    Text strings[sizeof labels / sizeof *labels];
    for (size_t i = 0; i < sizeof strings / sizeof *strings; ++i) strings[i] = text_from_cstr(labels[i]);
    UiBlueprintResource resources[] = {
        {.kind = UI_BLUEPRINT_IMAGE, .path = 0, .region = {1, 1, 6, 6}, .has_region = true},
        {.kind = UI_BLUEPRINT_FONT, .path = 2},
    };
    UiBlueprintPatch patch = {0, {{0, 0, 6, 6}, {2, 2, 2, 2}, PATCH_NINE, PATCH_TILE, PATCH_STRETCH}};
    UiBlueprintNode nodes[] = {
        {UI_VBOX, UI_BLUEPRINT_CHILD, UI_BLUEPRINT_NONE, 0, 1},
        {UI_HBOX, UI_BLUEPRINT_CHILD, 0, 1, 0},
        {UI_LABEL, UI_BLUEPRINT_CHILD, 1, 1, 3},
        {UI_BUTTON, UI_BLUEPRINT_CHILD, 0, 4, 2},
        {UI_TOOLTIP, UI_BLUEPRINT_TOOLTIP, 3, 6, 0},
        {UI_LABEL, UI_BLUEPRINT_CHILD, 4, 6, 1},
        {UI_NINEPATCH, UI_BLUEPRINT_CHILD, 0, 7, 3},
        {UI_TREEVIEW, UI_BLUEPRINT_CHILD, 0, 10, 2},
        {UI_HBOX, UI_BLUEPRINT_ITEM_TEMPLATE, 7, 12, 0},
        {UI_LABEL, UI_BLUEPRINT_CHILD, 8, 12, 2},
        {UI_HSLIDER, UI_BLUEPRINT_CHILD, 0, 14, 3},
    };
    UiBlueprintItem items[] = {
        {7, 6, UI_BLUEPRINT_NONE, false, true}, {8, 6, 0, false, false},
    };
    UiBlueprintProperty properties[] = {
        {.id = UI_PROP_SPACING, .as.value = {.kind = VALUE_FLOAT, .as.decimal = 3}},
        {.id = UI_PROP_NAME, .as.index = 5},
        {.id = UI_PROP_TEXT, .as.index = 8},
        {.id = UI_PROP_FONT, .as.index = 1},
        {.id = UI_PROP_TEXT, .as.index = 3},
        {.id = UI_PROP_TOOLTIP_DELAY, .as.value = {.kind = VALUE_FLOAT, .as.decimal = 0}},
        {.id = UI_PROP_TEXT, .as.index = 9},
        {.id = UI_PROP_SIZE, .as.value = {.kind = VALUE_VEC2, .as.vec2 = {45, 20}}},
        {.id = UI_PROP_NAME, .as.index = 7},
        {.id = UI_PROP_PATCH, .as.index = 0},
        {.id = UI_PROP_ITEMS, .as.list = {2, {.items = items}}},
        {.id = UI_PROP_ITEM_SIZE, .as.value = {.kind = VALUE_VEC2, .as.vec2 = {96, 18}}},
        {.id = UI_PROP_NAME, .as.index = 4},
        {.id = UI_PROP_BACKGROUND, .as.value = {.kind = VALUE_COLOR, .as.color = 0x206040ff}},
        {.id = UI_PROP_RANGE_MINIMUM, .as.value = {.kind = VALUE_FLOAT, .as.decimal = -10}},
        {.id = UI_PROP_RANGE_MAXIMUM, .as.value = {.kind = VALUE_FLOAT, .as.decimal = invalid ? -20 : 30}},
        {.id = UI_PROP_RANGE_VALUE, .as.value = {.kind = VALUE_FLOAT, .as.decimal = 7}},
    };
    UiBlueprintReference refs[] = {
        {.name = 3, .node = 3}, {.name = 5, .node = 2}, {.name = 7, .node = 6},
        {.name = 9, .node = 5}, {.name = 10, .node = 7}, {.name = 11, .node = 10},
    };
    UiBlueprintComponent component = {.node = 1, .path = 1};
    UiBlueprint definition = {
        .strings = strings, .string_count = sizeof strings / sizeof *strings,
        .resources = resources, .resource_count = sizeof resources / sizeof *resources,
        .patches = &patch, .patch_count = 1,
        .nodes = nodes, .node_count = sizeof nodes / sizeof *nodes,
        .properties = properties, .property_count = sizeof properties / sizeof *properties,
        .refs = refs, .ref_count = sizeof refs / sizeof *refs,
        .components = &component, .component_count = 1,
    };
    write_fixture(&definition, path);
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        if (argc > 2 && strcmp(argv[2], "--row") == 0) write_row_fixture(argv[1]);
        else if (argc > 2 && strcmp(argv[2], "--dialog") == 0) write_dialog_fixture(argv[1]);
        else write_runtime_fixture(argv[1], argc > 2);
        return 0;
    }
    test_corruption();
    test_legacy_scope();
    test_contract_values();
    test_contract_metadata();
    test_round_trip();
    test_prepared_collections();
    test_theme_edit_layout();
    test_large_collection_ids();
    test_text_runs();
    return 0;
}
