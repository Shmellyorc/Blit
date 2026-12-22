#ifndef BLIT_UI_CONTRACT_H
#define BLIT_UI_CONTRACT_H

#include "heap.h"
#include "file_system.h"
#include "string_value.h"

typedef enum {
    UI_CONTRACT_STRING, UI_CONTRACT_NUMBER, UI_CONTRACT_BOOL, UI_CONTRACT_COLOR,
    UI_CONTRACT_VEC2, UI_CONTRACT_RECT, UI_CONTRACT_ENUM, UI_CONTRACT_IMAGE,
    UI_CONTRACT_IMAGE_SLICE, UI_CONTRACT_RESOURCE, UI_CONTRACT_DICT, UI_CONTRACT_TYPE_COUNT,
} UiContractType;

typedef struct {
    Heap *schema_heap;
    Value contract;
    Heap *output_heap;
    uint64_t frame;
    AllocationSite site;
    bool stable_keys;
} UiContractContext;

typedef const char *(*UiContractResourceVisit)(void *context, bool image, Text path, Rect region, bool has_region);

Value ui_contract_field(Heap *heap, Value record, const char *name);
Value ui_contract_find_name(Heap *heap, Value records, Text name);
Value ui_contract_find_id(Heap *heap, Value records, Text id);
UiContractType ui_contract_type(Heap *heap, Value definition);
bool ui_contract_array(Heap *heap, Value definition);
Type ui_contract_value_type(UiContractType type, bool array);
const char *ui_contract_validate(Heap *heap, Value contract, StringBuilder *detail);
const char *ui_contract_canonicalize(Heap *heap, Value source, Value schema);
const char *ui_contract_copy_value(UiContractContext context, Value definition, Heap *source, Value input, Value *result);
const char *ui_contract_copy_data(Heap *source, Value input, Heap *target, uint64_t frame, AllocationSite site, Value *result);
void ui_contract_release_value(Heap *heap, Value value);
const char *ui_contract_encode(Heap *heap, Value input, FileBytes *result);
const char *ui_contract_decode(const FileBytes *bytes, Heap *heap, uint64_t frame, AllocationSite site, Value *result);
const char *ui_contract_image(Heap *heap, Value value, bool needs_region, Text *path, Rect *region, bool *has_region);
const char *ui_contract_visit_value(UiContractContext context, Value definition, Heap *source, Value value,
                                   UiContractResourceVisit visit, void *user);
const char *ui_contract_visit_resources(Heap *heap, Value contract, UiContractResourceVisit visit, void *user);

#endif
