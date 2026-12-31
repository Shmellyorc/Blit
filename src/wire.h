#ifndef BLIT_WIRE_H
#define BLIT_WIRE_H

#include "json.h"
#include "string_value.h"

enum { WIRE_MESSAGE_LIMIT = 8 * 1024 * 1024 };

typedef enum {
    WIRE_MESSAGE, WIRE_EOF, WIRE_INVALID, WIRE_IO_ERROR,
} WireStatus;

typedef struct {
    StringBuilder builder;
    bool failed;
} WireOutput;

bool wire_binary_stdio(void);
bool wire_waiting(FILE *input);
WireStatus wire_read(FILE *input, char **buffer, size_t *capacity, Text *message);
char *wire_diagnostic_message(const Diagnostic *diag, SourcePosition position, bool newline);
bool wire_send(FILE *out, WireOutput *message);
void wire_raw(WireOutput *out, const char *text);
void wire_append(WireOutput *out, Text text);
void wire_string(WireOutput *out, Text text);
void wire_cstr(WireOutput *out, const char *text);
void wire_int(WireOutput *out, int64_t value);
Value wire_get(Heap *heap, Value object, const char *name);
Text wire_text(Value value);
Value wire_at(Heap *heap, Value array, size_t index);
size_t wire_count(Heap *heap, Value collection);

#endif
