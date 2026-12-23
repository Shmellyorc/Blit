#ifndef BLIT_UI_BLUEPRINT_RUNTIME_H
#define BLIT_UI_BLUEPRINT_RUNTIME_H

#include "font.h"
#include "heap.h"
#include "ui_blueprint.h"
#include "ui_asset.h"

typedef struct UiBlueprintRefs UiBlueprintRefs;
typedef struct UiComponentInstance UiComponentInstance;

typedef struct {
    Heap *heap;
    uint64_t frame;
    AllocationSite site;
    AnimationSystem *animations;
    const GameClock *clock;
} UiBlueprintInstanceContext;

enum { UI_BLUEPRINT_ERROR_BYTES = 512 };

const char *ui_blueprint_prepare(UiAssets assets, Text path, UiPreparedBlueprint **result,
                                 char detail[UI_BLUEPRINT_ERROR_BYTES]);
const char *ui_blueprint_prepare_bytes(UiAssets assets, const FileBytes *bytes,
                                       UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES]);
const char *ui_blueprint_prepare_draft(UiAssets assets, const FileBytes *bytes, bool authoring,
                                       UiPreparedBlueprint **result, char detail[UI_BLUEPRINT_ERROR_BYTES]);
const char *ui_blueprint_validate_contract_data(const FileBytes *bytes, bool authoring);
void ui_blueprint_release(UiPreparedBlueprint *prepared);
void ui_blueprint_retain(UiPreparedBlueprint *prepared);
const char *ui_blueprint_instantiate(UiPreparedBlueprint *prepared, UiBlueprintInstanceContext context,
                                     Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES]);
const char *ui_blueprint_create_row(const UiItemTemplate *template, UiBlueprintInstanceContext context,
                                    Value *result, char detail[UI_BLUEPRINT_ERROR_BYTES]);
const char *ui_use_blueprint_item_template(UiNode *view, UiPreparedBlueprint *prepared, Value binder, Text caption);
bool ui_blueprint_node_ref(const UiNode *node, Text name, ObjectHandle *handle);
bool ui_blueprint_node_named(const UiNode *node, Text name, ObjectHandle *handle, bool *ambiguous);
void ui_blueprint_free_refs(UiBlueprintRefs *refs);
void ui_component_destroy(UiComponentInstance *instance);
const char *ui_component_get(UiBlueprintInstanceContext context, UiNode *node, Text name, Value *result);
const char *ui_component_set(UiBlueprintInstanceContext context, UiAssets assets, UiNode *node, Text name, Value value);
const char *ui_component_enum(UiNode *node, Text type, Text member, Value *result);
const char *ui_component_signal(UiNode *node, Text name, Value *result);
const char *ui_component_forward(UiBlueprintInstanceContext context, ObjectHandle owner, uint32_t signal_index,
                                 const Value *event, ObjectHandle *target, Value arguments[64], uint32_t *count);
const char *ui_component_validate_signal(UiBlueprintInstanceContext context, ObjectHandle owner, uint32_t signal_index,
                                         const Value *arguments);

#endif
