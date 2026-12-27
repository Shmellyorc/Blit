#include "source.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

struct ArenaChunk {
    ArenaChunk *next;
    size_t length;
    size_t used;
};

#if defined(_MSC_VER) && !defined(__clang__)
/* MSVC C uses the Windows CRT's malloc alignment. */
#ifdef _WIN64
enum { ARENA_ALIGNMENT = 16 };
#else
enum { ARENA_ALIGNMENT = 8 };
#endif
#else
enum { ARENA_ALIGNMENT = _Alignof(max_align_t) };
#endif

void *arena_alloc(Arena *arena, size_t size)
{
    const size_t alignment = ARENA_ALIGNMENT;
    const size_t header_size = (sizeof(ArenaChunk) + alignment - 1) / alignment * alignment;
    if (size > SIZE_MAX - alignment) {
        return NULL;
    }
    size_t aligned = (size + alignment - 1) / alignment * alignment;
    ArenaChunk *chunk = arena->head;
    if (!chunk || chunk->length - chunk->used < aligned) {
        size_t length = aligned > 4096 ? aligned : 4096;
        if (length > SIZE_MAX - header_size) {
            return NULL;
        }
        chunk = malloc(header_size + length);
        if (!chunk) {
            return NULL;
        }
        chunk->next = arena->head;
        chunk->length = length;
        chunk->used = 0;
        arena->head = chunk;
    }
    void *result = (unsigned char *)chunk + header_size + chunk->used;
    chunk->used += aligned;
    memset(result, 0, size);
    return result;
}

void arena_absorb(Arena *destination, Arena *source)
{
    if (source->head) {
        ArenaChunk *tail = source->head;
        while (tail->next) {
            tail = tail->next;
        }
        tail->next = destination->head;
        destination->head = source->head;
        source->head = NULL;
    }
}

void arena_destroy(Arena *arena)
{
    while (arena->head) {
        ArenaChunk *chunk = arena->head;
        arena->head = chunk->next;
        free(chunk);
    }
}

bool reserve(void *field, size_t *capacity, size_t needed, size_t element_size)
{
    if (needed <= *capacity) {
        return true;
    }
    size_t limit = SIZE_MAX / element_size;
    if (needed > limit) {
        return false;
    }
    size_t grown = *capacity ? *capacity : (limit < 8 ? limit : 8);
    while (grown < needed) {
        grown = grown <= limit / 2 ? grown * 2 : limit;
    }
    void *old;
    memcpy(&old, field, sizeof old);
    void *result = realloc(old, grown * element_size);
    if (!result) {
        return false;
    }
    memcpy(field, &result, sizeof result);
    *capacity = grown;
    return true;
}

Text text_from_cstr(const char *str)
{
    return (Text){str, strlen(str)};
}

bool text_equal(Text a, Text b)
{
    return a.length == b.length && (a.length == 0 || memcmp(a.data, b.data, a.length) == 0);
}

bool source_identifier(Text text)
{
    if (!text.length) return false;
    for (size_t i = 0; i < text.length; ++i) {
        char c = text.data[i];
        if (c != '_' && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(i && c >= '0' && c <= '9')) return false;
    }
    static const Text keywords[] = {
#define KEYWORD(token, name) {name, sizeof name - 1},
#include "source_keywords.def"
#undef KEYWORD
    };
    for (size_t i = 0; i < sizeof keywords / sizeof *keywords; ++i)
        if (text_equal(text, keywords[i])) return false;
    return true;
}

void diagnostic_set(Diagnostic *diag, const Source *source, Span span, const char *code,
                    const char *format, ...)
{
    if (diag->code) {
        return;
    }
    diag->source = source;
    diag->span = span;
    diag->code = code;
    va_list args;
    va_start(args, format);
    vsnprintf(diag->message, sizeof diag->message, format, args);
    va_end(args);
}

void diagnostic_note(Diagnostic *diag, const Source *source, Span span, const char *message)
{
    if (source && diag->note_count < sizeof diag->notes / sizeof *diag->notes) {
        diag->notes[diag->note_count++] = (DiagnosticNote){source, span, message};
    }
}

size_t utf8_width(const char *text, size_t length)
{
    if (!length) {
        return 0;
    }
    const unsigned char *s = (const unsigned char *)text;
    if (s[0] < 0x80) {
        return 1;
    }
    size_t width;
    if (s[0] >= 0xc2 && s[0] <= 0xdf) {
        width = 2;
    } else if (s[0] >= 0xe0 && s[0] <= 0xef) {
        width = 3;
    } else if (s[0] >= 0xf0 && s[0] <= 0xf4) {
        width = 4;
    } else {
        return 0;
    }
    if (width > length) {
        return 0;
    }
    for (size_t i = 1; i < width; ++i) {
        if ((s[i] & 0xc0) != 0x80) {
            return 0;
        }
    }
    if ((s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xed && s[1] >= 0xa0) ||
        (s[0] == 0xf0 && s[1] < 0x90) || (s[0] == 0xf4 && s[1] >= 0x90)) {
        return 0;
    }
    return width;
}

bool source_validate_utf8(const Source *source, Diagnostic *diag)
{
    for (size_t i = 0; i < source->length;) {
        size_t width = utf8_width(source->data + i, source->length - i);
        if (!width || source->data[i] == '\0') {
            diagnostic_set(diag, source, (Span){i, i + 1}, "BL1001",
                           "%s in source", width ? "NUL byte" : "invalid UTF-8 sequence");
            diag->help = width ? "Remove the zero byte or write it as a string escape."
                               : "Save the source file as UTF-8.";
            return false;
        }
        i += width;
    }
    return true;
}

SourcePosition source_scan_to(const Source *source, size_t *cursor, size_t offset, SourcePosition position)
{
    if (offset > source->length) {
        offset = source->length;
    }
    size_t i = *cursor;
    while (i < offset) {
        if (source->data[i] == '\n') {
            ++position.line;
            position.column = 1;
            position.utf16_column = 1;
            ++i;
            continue;
        }
        size_t width = utf8_width(source->data + i, source->length - i);
        if (width > offset - i) {
            break;
        }
        ++position.column;
        position.utf16_column += width == 4 ? 2 : 1;
        i += width ? width : 1;
    }
    *cursor = i;
    return position;
}

SourcePosition source_position(const Source *source, size_t offset)
{
    if (!source->data && source->position_count) {
        size_t start = 0, end = source->position_count;
        while (start + 1 < end) {
            size_t middle = start + (end - start) / 2;
            if (source->positions[middle].offset <= offset) {
                start = middle;
            } else {
                end = middle;
            }
        }
        return source->positions[start].position;
    }
    size_t cursor = 0;
    return source->data ? source_scan_to(source, &cursor, offset, (SourcePosition){1, 1, 1}) :
                          (SourcePosition){1, 1, 1};
}

void source_location(const Source *source, size_t offset, size_t *line, size_t *column)
{
    SourcePosition position = source_position(source, offset);
    *line = position.line;
    *column = position.column;
}
