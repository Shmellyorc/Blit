#ifndef BLIT_UI_THEME_DOCUMENT_H
#define BLIT_UI_THEME_DOCUMENT_H

#include "heap.h"
#include "ui_theme_asset.h"

bool ui_theme_style_property(UiPropertyId property);
const char *ui_theme_compile_document(Heap *heap, Value document, UiThemeDefinition *definition, StringBuilder *detail);
const char *ui_theme_open_document(Heap *heap, uint64_t frame, AllocationSite site, const UiThemeDefinition *definition,
                                   Value *document);

#endif
