#ifndef BLIT_UI_WORKSPACE_H
#define BLIT_UI_WORKSPACE_H

#include "heap.h"
#include "string_value.h"

typedef struct {
    Heap *heap;
    uint64_t frame;
    AllocationSite site;
    StringBuilder *detail;
} UiWorkspaceContext;

const char *ui_workspace_open(UiWorkspaceContext context, Text path, Value *result);
const char *ui_workspace_save(UiWorkspaceContext context, Text path, Value settings);
const char *ui_workspace_assets(UiWorkspaceContext context, Value project, Value *result);
const char *ui_workspace_rebuild(UiWorkspaceContext context, Value project, Text changed, bool revisions, Value *result);

#endif
