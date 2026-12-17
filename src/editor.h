#ifndef BLIT_EDITOR_H
#define BLIT_EDITOR_H

#include "wire.h"

char *editor_uri_path(Text uri);
char *editor_blueprint_path(Text uri);
void editor_write_uri(WireOutput *out, const char *path);
void editor_blueprint_location(WireOutput *out, const char *path, uint32_t line, size_t length);
void editor_range(WireOutput *out, const Source *source, Span span);
void editor_location(WireOutput *out, const Source *source, Span span);
bool editor_offset(const Source *source, Value position, Heap *heap, size_t *offset);
bool editor_identifier(Text text);

#endif
