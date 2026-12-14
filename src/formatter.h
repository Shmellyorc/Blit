#ifndef BLIT_FORMATTER_H
#define BLIT_FORMATTER_H

#include "value.h"

typedef struct {
    unsigned indent_width;
    bool tabs;
} FormatOptions;

bool format_source(const Source *source, FormatOptions options, Diagnostic *diag, Value *formatted);

#endif
