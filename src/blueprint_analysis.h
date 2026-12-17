#ifndef BLIT_BLUEPRINT_ANALYSIS_H
#define BLIT_BLUEPRINT_ANALYSIS_H

#include "program.h"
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
UiKind blueprint_origin_kind(BlueprintOrigin origin);
bool blueprint_mark_mutable(Program *program, BlueprintStorageChange change, const Source *source,
                            Span span, Diagnostic *diag);

#endif
