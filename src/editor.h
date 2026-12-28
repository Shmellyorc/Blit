#ifndef BLIT_EDITOR_H
#define BLIT_EDITOR_H

#include "wire.h"

char *editor_uri_path(Text uri);
void editor_write_uri(WireOutput *out, const char *path);
void editor_write_range(WireOutput *out, SourcePosition start, SourcePosition end);
void editor_range(WireOutput *out, const Source *source, Span span);
void editor_location(WireOutput *out, const Source *source, Span span);
bool editor_offset(const Source *source, Value position, Heap *heap, size_t *offset);
bool editor_identifier(Text text);

#endif
