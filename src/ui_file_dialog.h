#ifndef BLIT_UI_FILE_DIALOG_H
#define BLIT_UI_FILE_DIALOG_H

#include "heap.h"

typedef struct {
    const char *root;
    const char *prepared_location;
    Text location;
    Text extension;
    Text title;
    Text name;
    Vec2 size;
    bool has_size;
    bool directories;
} UiFileDialogOptions;

const char *ui_prepare_file_dialog_location(const char *root, Text location, char **result);
const char *ui_make_file_dialog(Heap *heap, uint64_t frame, AllocationSite site,
                               UiFileDialogOptions options, Value *result);

#endif
