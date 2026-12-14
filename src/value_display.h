#ifndef BLIT_VALUE_DISPLAY_H
#define BLIT_VALUE_DISPLAY_H

#include "heap.h"
#include "string_value.h"

bool value_display_append(Heap *heap, StringBuilder *output, Value value);
bool value_display_write(Heap *heap, FILE *output, Value value);

#endif
