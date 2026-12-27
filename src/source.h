#ifndef BLIT_SOURCE_H
#define BLIT_SOURCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    size_t start;
    size_t end;
} Span;

typedef struct {
    const char *data;
    size_t length;
} Text;

typedef struct {
    size_t line;
    size_t column;
    size_t utf16_column;
} SourcePosition;

typedef struct {
    size_t offset;
    SourcePosition position;
} SourcePoint;

typedef struct {
    const char *path;
    const char *data;
    size_t length;
    const SourcePoint *positions;
    size_t position_count;
} Source;

typedef struct {
    const Source *source;
    Span span;
    const char *message;
} DiagnosticNote;

typedef struct {
    const Source *source;
    Span span;
    const char *code;
    bool warning;
    DiagnosticNote notes[4];
    size_t note_count;
    char message[512];
    const char *help;
    Text native_operation;
    const char *resource_kind;
    const char *memory_operation;
    const char *lifetime;
} Diagnostic;

typedef struct {
    const Source *source;
    Span span;
    Text function;
    bool async_origin;
} DiagnosticFrame;

typedef struct {
    bool json;
    bool color;
} DiagnosticStyle;

void diagnostic_set(Diagnostic *diag, const Source *source, Span span, const char *code,
                    const char *format, ...);
void diagnostic_print(FILE *out, const Diagnostic *diag);
void diagnostic_write(FILE *out, DiagnosticStyle style, const Diagnostic *diag,
                      const DiagnosticFrame *frames, size_t frame_count);
bool diagnostic_terminal_color(FILE *out);
void diagnostic_note(Diagnostic *diag, const Source *source, Span span, const char *message);
SourcePosition source_position(const Source *source, size_t offset);
SourcePosition source_scan_to(const Source *source, size_t *cursor, size_t offset, SourcePosition position);
void source_location(const Source *source, size_t offset, size_t *line, size_t *column);
bool source_validate_utf8(const Source *source, Diagnostic *diag);
size_t utf8_width(const char *text, size_t length);

bool text_equal(Text a, Text b);
Text text_from_cstr(const char *str);
bool source_identifier(Text text);

bool reserve(void *data, size_t *capacity, size_t needed, size_t element_size);
#define VECTOR_PUSH(vector, value) \
    (reserve(&(vector)->data, &(vector)->capacity, (vector)->count + 1, \
             sizeof *(vector)->data) ? ((vector)->data[(vector)->count++] = (value), true) : false)

typedef struct ArenaChunk ArenaChunk;
typedef struct {
    ArenaChunk *head;
} Arena;

void *arena_alloc(Arena *arena, size_t size);
void arena_absorb(Arena *destination, Arena *source);
void arena_destroy(Arena *arena);

#endif
