#ifndef BLIT_UI_WORKSPACE_H
#define BLIT_UI_WORKSPACE_H

#include "ui_blueprint_runtime.h"
#include "string_value.h"

typedef struct {
    Heap *heap;
    uint64_t frame;
    AllocationSite site;
    StringBuilder *detail;
} UiWorkspaceContext;

const char *ui_workspace_find_legacy(const char *root, char **manifest);
const char *ui_workspace_read(UiWorkspaceContext context, const char *manifest, Value *document);
const char *ui_workspace_validate_settings(Heap *heap, Value settings, bool legacy, StringBuilder *detail);
HeapStatus ui_workspace_copy_authoring(Heap *heap, Value from, Value to);

const char *ui_workspace_open(UiWorkspaceContext context, Text path, Value *result);
const char *ui_workspace_save(UiWorkspaceContext context, Text path, Value settings);
const char *ui_workspace_assets(UiWorkspaceContext context, Value project, Value *result);
const char *ui_workspace_definition_files(const char *root, FileNames *files);
const char *ui_workspace_rebuild(UiWorkspaceContext context, Value project, Text changed, bool revisions,
                                 const UiAssets *validation_assets, Value *result, char issue[UI_BLUEPRINT_ERROR_BYTES]);

#endif
