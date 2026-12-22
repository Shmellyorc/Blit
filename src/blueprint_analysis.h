#ifndef BLIT_BLUEPRINT_ANALYSIS_H
#define BLIT_BLUEPRINT_ANALYSIS_H

#include "program.h"
#include "heap.h"
#include "ui_blueprint.h"

struct BlueprintAsset {
    const char *file;
    Text path;
    UiBlueprint index;
    uint8_t *kinds;
    bool may_change;
    BlueprintAsset *next;
};

typedef struct {
    Text path;
    const Text *root; // NULL uses the project root. A present, unknown string defers resolution.
    bool prefix;
} BlueprintStorageChange;

BlueprintOrigin blueprint_asset_origin(Program *program, Text path, const Source *source, Span span, Diagnostic *diag);
bool blueprint_origin_known(BlueprintOrigin origin);
const char *blueprint_contract_decode(BlueprintOrigin origin, Heap *heap, Value *result);
typedef struct {
    BlueprintOrigin origin, value_origin;
    Text name, member;
    Span name_span, member_span, value_span;
    Type value_type;
} BlueprintContractCall;
bool blueprint_contract_diagnose(Program *program, NativeId operation, BlueprintContractCall call,
                                 const Source *source, Diagnostic *diag);
BlueprintOrigin blueprint_enum_origin(Program *program, BlueprintOrigin origin, Text name, Text member);
BlueprintOrigin blueprint_property_origin(Program *program, BlueprintOrigin origin, Text name);
bool blueprint_snapshot_diagnose(Program *program, BlueprintOrigin origin, const Source *source, Span span, Diagnostic *diag);
BlueprintOrigin blueprint_data_child(Program *program, BlueprintOrigin origin, Text name, bool numeric, Text *description);
UiKind blueprint_origin_kind(BlueprintOrigin origin);
bool blueprint_mark_mutable(Program *program, BlueprintStorageChange change, const Source *source,
                            Span span, Diagnostic *diag);

#endif
