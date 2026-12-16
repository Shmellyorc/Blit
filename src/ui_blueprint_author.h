#ifndef BLIT_UI_BLUEPRINT_AUTHOR_H
#define BLIT_UI_BLUEPRINT_AUTHOR_H

#include "ui_blueprint_project.h"
#include "heap.h"

const char *ui_blueprint_compile_tree(Heap *heap, Value tree, const char *root, Text path,
                                      FileBytes *compiled, StringBuilder *detail);
const char *ui_blueprint_write_project(const char *root, Text path, const FileBytes *compiled);
const char *ui_blueprint_open_tree(Heap *heap, uint64_t frame, AllocationSite site, const char *root,
                                   Text path, Value *tree);

#endif
