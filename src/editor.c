#include "editor.h"
#include "paths.h"

#include <stdlib.h>
#include <string.h>

static int hex_digit(unsigned char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static char *uri_path(Text uri, const char *scheme)
{
    size_t start = strlen(scheme);
    if (uri.length <= start || memcmp(uri.data, scheme, start) != 0) {
        return NULL;
    }
    if (uri.length - start >= 10 && memcmp(uri.data + start, "localhost/", 10) == 0) {
        start += 9;
    } else if (uri.data[start] != '/') {
#ifdef _WIN32
        start -= 2;
#else
        return NULL;
#endif
    }
    char *decoded = malloc(uri.length - start + 1);
    if (!decoded) {
        return NULL;
    }
    size_t length = 0;
    for (size_t at = start; at < uri.length; ++at) {
        unsigned char byte = (unsigned char)uri.data[at];
        if (byte == '%' && uri.length - at >= 3) {
            int high = hex_digit((unsigned char)uri.data[at + 1]);
            int low = hex_digit((unsigned char)uri.data[at + 2]);
            if (high >= 0 && low >= 0) {
                byte = (unsigned char)(high * 16 + low);
                at += 2;
            } else {
                free(decoded);
                return NULL;
            }
        } else if (byte == '%' || byte == '?' || byte == '#') {
            free(decoded);
            return NULL;
        }
        if (!byte) {
            free(decoded);
            return NULL;
        }
        decoded[length++] = (char)byte;
    }
    decoded[length] = '\0';
    const char *path = decoded;
#ifdef _WIN32
    if (length >= 3 && decoded[0] == '/' && decoded[1] != '/' && decoded[2] == ':') {
        ++path;
    }
#endif
    char *result = NULL;
    if (path_normalize(text_from_cstr(path), &result) || !path_root_length(result)) {
        free(result);
        result = NULL;
    }
#ifdef _WIN32
    // An unsaved document only has a URI spelling until its file exists.
    if (result) path_normalize_unc_server(result);
#endif
    free(decoded);
    return result;
}

char *editor_uri_path(Text uri)
{
    return uri_path(uri, "file://");
}

char *editor_blueprint_path(Text uri)
{
    return uri_path(uri, "blit-blueprint://");
}

static void write_uri(WireOutput *out, const char *path, const char *scheme)
{
    static const char hex[] = "0123456789ABCDEF";
    wire_raw(out, "\"");
    wire_raw(out, scheme);
#ifdef _WIN32
    if (strncmp(path, "//?/UNC/", 8) == 0) {
        path += 8;
    } else if (strncmp(path, "//?/", 4) == 0 && path[4] && path[5] == ':') {
        wire_raw(out, "/");
        path += 4;
    } else if (path[0] != '/') {
        wire_raw(out, "/");
    } else if (path[1] == '/') {
        path += 2;
    }
#endif
    for (size_t i = 0; path[i]; ++i) {
        unsigned char c = (unsigned char)path[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') {
            wire_append(out, (Text){path + i, 1});
        } else {
            char encoded[] = {'%', hex[c >> 4], hex[c & 15]};
            wire_append(out, (Text){encoded, sizeof encoded});
        }
    }
    wire_raw(out, "\"");
}

void editor_write_uri(WireOutput *out, const char *path)
{
    write_uri(out, path, "file://");
}

void editor_blueprint_location(WireOutput *out, const char *path, uint32_t line, size_t length)
{
    wire_raw(out, "{\"uri\":");
    write_uri(out, path, "blit-blueprint://");
    wire_raw(out, ",\"range\":{\"start\":{\"line\":");
    wire_int(out, line);
    wire_raw(out, ",\"character\":0},\"end\":{\"line\":");
    wire_int(out, line);
    wire_raw(out, ",\"character\":");
    wire_int(out, (int64_t)length);
    wire_raw(out, "}}}");
}

static void editor_position(WireOutput *out, const Source *source, size_t offset)
{
    SourcePosition position = source_position(source, offset);
    wire_raw(out, "{\"line\":");
    wire_int(out, (int64_t)(position.line - 1));
    wire_raw(out, ",\"character\":");
    wire_int(out, (int64_t)(position.utf16_column - 1));
    wire_raw(out, "}");
}

void editor_range(WireOutput *out, const Source *source, Span span)
{
    wire_raw(out, "{\"start\":");
    editor_position(out, source, span.start);
    wire_raw(out, ",\"end\":");
    editor_position(out, source, span.end < span.start ? span.start : span.end);
    wire_raw(out, "}");
}

void editor_location(WireOutput *out, const Source *source, Span span)
{
    wire_raw(out, "{\"uri\":");
    editor_write_uri(out, source->path);
    wire_raw(out, ",\"range\":");
    editor_range(out, source, span);
    wire_raw(out, "}");
}

bool editor_offset(const Source *source, Value position, Heap *heap, size_t *offset)
{
    int64_t line, character;
    if (!value_as_integer(wire_get(heap, position, "line"), &line) || line < 0 ||
        !value_as_integer(wire_get(heap, position, "character"), &character) || character < 0) {
        return false;
    }
    size_t at = 0;
    for (int64_t i = 0; i < line; ++i) {
        const char *newline = memchr(source->data + at, '\n', source->length - at);
        if (!newline) {
            return false;
        }
        at = (size_t)(newline - source->data) + 1;
    }
    int64_t column = 0;
    while (at < source->length && column < character &&
           source->data[at] != '\n' &&
           !(source->data[at] == '\r' && at + 1 < source->length && source->data[at + 1] == '\n')) {
        size_t width = utf8_width(source->data + at, source->length - at);
        column += width == 4 ? 2 : 1;
        at += width ? width : 1;
    }
    if (column > character) {
        return false;
    }
    *offset = at;
    return true;
}

bool editor_identifier(Text text)
{
    if (!text.length) {
        return false;
    }
    Source source = {.path = "<identifier>", .data = text.data, .length = text.length};
    Diagnostic diag = {0};
    Lexer lexer = {.source = &source, .diag = &diag};
    Token token = lexer_next(&lexer);
    return token.kind == TOK_NAME && token.span.start == 0 && token.span.end == text.length;
}
