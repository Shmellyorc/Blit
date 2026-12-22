#ifndef BLIT_UI_BLUEPRINT_AUTHOR_H
#define BLIT_UI_BLUEPRINT_AUTHOR_H

#include "ui_blueprint_project.h"
#include "ui_blueprint_runtime.h"

typedef const char *(*UiBlueprintLookup)(void *context, Text path, UiBlueprint *definition);

const char *ui_blueprint_root_properties(Heap *heap, uint64_t frame, AllocationSite site,
                                         const UiBlueprint *definition, Value *result);
const char *ui_blueprint_compile_tree(Heap *heap, Value tree, const char *root, Text path,
                                      FileBytes *compiled, StringBuilder *detail);
const char *ui_blueprint_compile_draft(Heap *heap, Value tree, const char *root, Text path, Text source,
                                       FileBytes *compiled, StringBuilder *detail);
const char *ui_blueprint_open_tree(Heap *heap, uint64_t frame, AllocationSite site, const char *root,
                                   Text path, Value *tree);
const char *ui_blueprint_recompile(const char *root, Text path, const FileBytes *original,
                                   UiBlueprintLookup lookup, void *context, FileBytes *compiled,
                                   StringBuilder *detail);
const char *ui_blueprint_author_instance(UiAssets assets, UiBlueprintInstanceContext context, Text path,
                                         const FileBytes *compiled, bool authoring, Value *preview,
                                         char issue[UI_BLUEPRINT_ERROR_BYTES]);

#endif
