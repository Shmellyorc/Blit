#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "wire.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <poll.h>
#endif

bool wire_binary_stdio(void)
{
#ifdef _WIN32
    return _setmode(_fileno(stdin), _O_BINARY) >= 0 && _setmode(_fileno(stdout), _O_BINARY) >= 0;
#else
    return true;
#endif
}

bool wire_waiting(FILE *input)
{
#ifdef _WIN32
    HANDLE handle = (HANDLE)_get_osfhandle(_fileno(input));
    if (GetFileType(handle) == FILE_TYPE_PIPE) {
        DWORD bytes;
        return PeekNamedPipe(handle, NULL, 0, NULL, &bytes, NULL) ? bytes != 0 :
               GetLastError() == ERROR_BROKEN_PIPE;
    }
    return WaitForSingleObject(handle, 0) == WAIT_OBJECT_0;
#else
    struct pollfd file = {.fd = fileno(input), .events = POLLIN};
    return poll(&file, 1, 0) > 0;
#endif
}

static bool ascii_equal(Text field, const char *name)
{
    if (field.length != strlen(name)) {
        return false;
    }
    for (size_t i = 0; i < field.length; ++i) {
        char c = field.data[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != name[i]) {
            return false;
        }
    }
    return true;
}

static bool body_size(Text value, size_t *result)
{
    size_t size = 0;
    if (!value.length) {
        return false;
    }
    for (size_t i = 0; i < value.length; ++i) {
        unsigned digit = (unsigned char)value.data[i] - (unsigned)'0';
        if (digit > 9 || size > (WIRE_MESSAGE_LIMIT - digit) / 10) {
            return false;
        }
        size = size * 10 + digit;
    }
    *result = size;
    return size > 0;
}

WireStatus wire_read(FILE *input, char **buffer, size_t *capacity, Text *message)
{
    char header[4096];
    size_t bytes = 0, start = 0, length = 0;
    for (;;) {
        int c = fgetc(input);
        if (c == EOF) {
            return (bytes || ferror(input)) ? WIRE_IO_ERROR : WIRE_EOF;
        }
        if (bytes == sizeof header || (c < 0x20 && c != '\r' && c != '\n' && c != '\t') || c > 0x7e) {
            return WIRE_INVALID;
        }
        header[bytes++] = (char)c;
        if (c != '\n') {
            continue;
        }
        if (bytes - start < 2 || header[bytes - 2] != '\r') {
            return WIRE_INVALID;
        }
        size_t end = bytes - 2;
        if (start == end) {
            break;
        }
        const char *field = memchr(header + start, ':', end - start);
        if (!field || field == header + start) {
            return WIRE_INVALID;
        }
        size_t separator = (size_t)(field - header);
        if (ascii_equal((Text){header + start, separator - start}, "content-length")) {
            size_t value_start = separator + 1;
            while (value_start < end && (header[value_start] == ' ' || header[value_start] == '\t')) {
                ++value_start;
            }
            while (end > value_start && (header[end - 1] == ' ' || header[end - 1] == '\t')) {
                --end;
            }
            if (length || !body_size((Text){header + value_start, end - value_start}, &length)) {
                return WIRE_INVALID;
            }
        }
        start = bytes;
    }
    if (!length) {
        return WIRE_INVALID;
    }
    if (!reserve(buffer, capacity, length, 1) || fread(*buffer, 1, length, input) != length) {
        return WIRE_IO_ERROR;
    }
    *message = (Text){*buffer, length};
    return WIRE_MESSAGE;
}

char *wire_diagnostic_message(const Diagnostic *diag, SourcePosition position, bool newline)
{
    size_t size = strlen(diag->source->path) + strlen(diag->message) + strlen(diag->code) + 64;
    char *message = malloc(size);
    if (message) {
        snprintf(message, size, "%s:%zu:%zu: error[%s]: %s%s", diag->source->path,
                 position.line, position.column, diag->code, diag->message, newline ? "\n" : "");
    }
    return message;
}

bool wire_send(FILE *out, WireOutput *message)
{
    Text text = message->builder.string ? string_text(message->builder.string) : (Text){0};
    bool success = !message->failed && text.length > 0 && text.length <= WIRE_MESSAGE_LIMIT &&
                   fprintf(out, "Content-Length: %zu\r\n\r\n", text.length) >= 0 &&
                   fwrite(text.data, 1, text.length, out) == text.length && fflush(out) == 0;
    string_builder_destroy(&message->builder);
    *message = (WireOutput){0};
    return success;
}

void wire_append(WireOutput *out, Text text)
{
    size_t length = out->builder.string ? string_text(out->builder.string).length : 0;
    if (!out->failed) {
        out->failed = text.length > WIRE_MESSAGE_LIMIT - length ||
                      !string_builder_append(&out->builder, text);
    }
}

void wire_raw(WireOutput *out, const char *text)
{
    wire_append(out, text_from_cstr(text));
}

void wire_string(WireOutput *out, Text text)
{
    wire_raw(out, "\"");
    size_t start = 0;
    for (size_t i = 0; i < text.length && !out->failed;) {
        unsigned char c = (unsigned char)text.data[i];
        size_t width = utf8_width(text.data + i, text.length - i);
        if (!width || c < 0x20 || c == 0x7f || c == '\\' || c == '"') {
            wire_append(out, (Text){text.data + start, i - start});
            if (!width) {
                wire_raw(out, "\\ufffd");
            } else if (c == '\\' || c == '"') {
                char escaped[2] = {'\\', (char)c};
                wire_append(out, (Text){escaped, 2});
            } else {
                char escaped[7];
                snprintf(escaped, sizeof escaped, "\\u%04x", (unsigned)c);
                wire_raw(out, escaped);
            }
            start = i + (width ? width : 1);
        }
        i += width ? width : 1;
    }
    if (start < text.length) {
        wire_append(out, (Text){text.data + start, text.length - start});
    }
    wire_raw(out, "\"");
}

void wire_cstr(WireOutput *out, const char *text)
{
    wire_string(out, text_from_cstr(text));
}

void wire_int(WireOutput *out, int64_t value)
{
    char number[32];
    snprintf(number, sizeof number, "%" PRId64, value);
    wire_raw(out, number);
}

Value wire_get(Heap *heap, Value object, const char *name)
{
    Value result = {.kind = VALUE_NIL};
    heap_dict_get(heap, object, value_string(text_from_cstr(name)), &result);
    return result;
}

Text wire_text(Value value)
{
    return value_type(value) == TYPE_STRING ? value_string_text(value) : (Text){0};
}

Value wire_at(Heap *heap, Value array, size_t index)
{
    Value result = {.kind = VALUE_NIL};
    heap_array_get(heap, array, index, &result);
    return result;
}

size_t wire_count(Heap *heap, Value collection)
{
    size_t result = 0;
    heap_count(heap, collection, &result);
    return result;
}
