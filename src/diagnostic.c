#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "source.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

bool diagnostic_terminal_color(FILE *out)
{
    const char *term = getenv("TERM");
    const char *no_color = getenv("NO_COLOR");
    if ((term && strcmp(term, "dumb") == 0) || (no_color && no_color[0])) {
        return false;
    }
#ifdef _WIN32
    int fd = _fileno(out);
    if (fd < 0 || !_isatty(fd)) {
        return false;
    }
    DWORD mode;
    HANDLE console = (HANDLE)_get_osfhandle(fd);
    return GetConsoleMode(console, &mode) &&
           (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
    return isatty(fileno(out)) != 0;
#endif
}

static Span bounded_span(const Source *source, Span span)
{
    if (span.start > source->length) {
        span.start = source->length;
    }
    if (span.end > source->length) {
        span.end = source->length;
    }
    if (span.end < span.start) {
        span.end = span.start;
    }
    return span;
}

static void json_string(FILE *out, Text text)
{
    fputc('"', out);
    for (size_t i = 0; i < text.length;) {
        unsigned char byte = (unsigned char)text.data[i];
        size_t width = utf8_width(text.data + i, text.length - i);
        if (!width) {
            fputs("\\ufffd", out);
        } else if (byte == '"' || byte == '\\') {
            fputc('\\', out);
            fputc(byte, out);
        } else if (byte < 0x20 || byte == 0x7f) {
            fprintf(out, "\\u%04x", (unsigned)byte);
        } else {
            fwrite(text.data + i, 1, width, out);
        }
        i += width ? width : 1;
    }
    fputc('"', out);
}

static void json_cstr(FILE *out, const char *str)
{
    if (str) {
        json_string(out, text_from_cstr(str));
    } else {
        fputs("null", out);
    }
}

static void json_position(FILE *out, const Source *source, size_t offset)
{
    SourcePosition p = source_position(source, offset);
    fprintf(out, "{\"byte\":%zu,\"line\":%zu,\"column\":%zu,\"utf16Column\":%zu}",
            offset, p.line, p.column, p.utf16_column);
}

static void json_location(FILE *out, const Source *source, Span span)
{
    if (!source) {
        fputs("null", out);
        return;
    }
    span = bounded_span(source, span);
    fputs("{\"file\":", out);
    json_cstr(out, source->path);
    fputs(",\"start\":", out);
    json_position(out, source, span.start);
    fputs(",\"end\":", out);
    json_position(out, source, span.end);
    fputc('}', out);
}

static void write_json(FILE *out, const Diagnostic *diag, const DiagnosticFrame *frames,
                       size_t frame_count)
{
    fputs("{\"version\":1,\"severity\":", out);
    json_cstr(out, diag->warning ? "warning" : "error");
    fputs(",\"code\":", out);
    json_cstr(out, diag->code);
    fputs(",\"message\":", out);
    json_cstr(out, diag->message);
    fputs(",\"location\":", out);
    json_location(out, diag->source, diag->span);
    fputs(",\"help\":", out);
    json_cstr(out, diag->help);
    fputs(",\"nativeOperation\":", out);
    if (diag->native_operation.data) {
        json_string(out, diag->native_operation);
    } else {
        fputs("null", out);
    }
    if (diag->resource_kind) {
        fputs(",\"resourceKind\":", out);
        json_cstr(out, diag->resource_kind);
    }
    if (diag->memory_operation) {
        fputs(",\"memoryOperation\":", out);
        json_cstr(out, diag->memory_operation);
    }
    if (diag->lifetime) {
        fputs(",\"lifetime\":", out);
        json_cstr(out, diag->lifetime);
    }
    fputs(",\"related\":[", out);
    for (size_t i = 0; i < diag->note_count; ++i) {
        DiagnosticNote note = diag->notes[i];
        if (i) {
            fputc(',', out);
        }
        fputs("{\"message\":", out);
        json_cstr(out, note.message);
        fputs(",\"location\":", out);
        json_location(out, note.source, note.span);
        fputc('}', out);
    }
    fputs("],\"trace\":[", out);
    for (size_t i = frame_count; i > 0; --i) {
        DiagnosticFrame frame = frames[i - 1];
        if (i != frame_count) {
            fputc(',', out);
        }
        fputs("{\"function\":", out);
        json_string(out, frame.function);
        fputs(",\"location\":", out);
        json_location(out, frame.source, frame.span);
        fprintf(out, ",\"asyncOrigin\":%s}", frame.async_origin ? "true" : "false");
    }
    fputs("]}\n", out);
}

static void text_write(FILE *out, Text text)
{
    for (size_t i = 0; i < text.length;) {
        unsigned char byte = (unsigned char)text.data[i];
        size_t width = utf8_width(text.data + i, text.length - i);
        if (byte < 0x20 || byte == 0x7f) {
            fprintf(out, "\\x%02x", (unsigned)byte);
        } else if (width) {
            fwrite(text.data + i, 1, width, out);
        } else {
            fputs("\xef\xbf\xbd", out);
        }
        i += width ? width : 1;
    }
}

static void text_location(FILE *out, const Source *source, size_t offset)
{
    SourcePosition p = source_position(source, offset);
    text_write(out, text_from_cstr(source->path));
    fprintf(out, ":%zu:%zu", p.line, p.column);
}

static void repeat(FILE *out, int byte, size_t count)
{
    while (count--) {
        fputc(byte, out);
    }
}

static size_t display_width(const Source *source, size_t from, size_t to)
{
    size_t column = 0;
    for (size_t i = from; i < to;) {
        size_t width = utf8_width(source->data + i, to - i);
        column += source->data[i] == '\t' ? 4 - column % 4 : 1;
        i += width ? width : 1;
    }
    return column;
}

static void snippet_line(FILE *out, const Source *source, Span span, size_t line, int gutter,
                         const char *paint, const char *reset)
{
    size_t start = span.start;
    while (start && source->data[start - 1] != '\n') {
        --start;
    }
    size_t end = start;
    while (end < source->length && source->data[end] != '\n') {
        ++end;
    }
    if (end > start && source->data[end - 1] == '\r') {
        --end;
    }
    fprintf(out, " %*zu | ", gutter, line);
    size_t column = 0;
    for (size_t i = start; i < end;) {
        unsigned char byte = (unsigned char)source->data[i];
        size_t width = utf8_width(source->data + i, end - i);
        if (byte == '\t') {
            size_t spaces = 4 - column % 4;
            repeat(out, ' ', spaces);
            column += spaces;
        } else {
            if (!width || byte < 0x20 || byte == 0x7f) {
                fputc('?', out);
            } else {
                fwrite(source->data + i, 1, width, out);
            }
            ++column;
        }
        i += width ? width : 1;
    }
    fprintf(out, "\n %*s | ", gutter, "");
    size_t before = display_width(source, start, span.start < end ? span.start : end);
    size_t through = display_width(source, start, span.end < end ? span.end : end);
    repeat(out, ' ', before);
    fprintf(out, "%s^", paint);
    if (through > before) {
        repeat(out, '~', through - before - 1);
    }
    fprintf(out, "%s\n", reset);
}

static void snippet(FILE *out, const Source *source, Span span, const char *paint, const char *reset)
{
    span = bounded_span(source, span);
    size_t first = source_position(source, span.start).line;
    size_t last = source_position(source, span.end > span.start ? span.end - 1 : span.end).line;
    int gutter = 1;
    for (size_t value = last; value >= 10; value /= 10) {
        ++gutter;
    }
    fprintf(out, " %*s |\n", gutter, "");
    snippet_line(out, source, span, first, gutter, paint, reset);
    if (last > first) {
        if (last - first > 1) {
            fprintf(out, " %*s | ...\n", gutter, "");
        }
        size_t start = span.end - 1;
        while (start && source->data[start - 1] != '\n') {
            --start;
        }
        snippet_line(out, source, (Span){start, span.end}, last, gutter, paint, reset);
    }
}

static void write_text(FILE *out, DiagnosticStyle style, const Diagnostic *diag,
                       const DiagnosticFrame *frames, size_t frame_count)
{
    const char *paint = !style.color ? "" : diag->warning ? "\x1b[1;33m" : "\x1b[1;31m";
    const char *reset = style.color ? "\x1b[0m" : "";
    if (diag->source) {
        text_location(out, diag->source, diag->span.start);
        fputs(": ", out);
    }
    fprintf(out, "%s%s[%s]%s: ", paint, diag->warning ? "warning" : "error", diag->code, reset);
    text_write(out, text_from_cstr(diag->message));
    fputc('\n', out);
    if (diag->source && diag->source->data) {
        snippet(out, diag->source, diag->span, paint, reset);
    }
    for (size_t i = 0; i < diag->note_count; ++i) {
        DiagnosticNote note = diag->notes[i];
        fputs("  note: ", out);
        text_write(out, text_from_cstr(note.message));
        fputs(" (", out);
        text_location(out, note.source, note.span.start);
        fputs(")\n", out);
        if (note.source->data) {
            snippet(out, note.source, note.span, "", "");
        }
    }
    if (diag->help) {
        fputs("  help: ", out);
        text_write(out, text_from_cstr(diag->help));
        fputc('\n', out);
    }
    if (diag->resource_kind) fprintf(out, "  resource kind: %s\n", diag->resource_kind);
    if (diag->memory_operation) fprintf(out, "  memory operation: %s\n", diag->memory_operation);
    if (diag->lifetime) fprintf(out, "  lifetime: %s\n", diag->lifetime);
    if (diag->native_operation.data) {
        fputs("  native operation: ", out);
        text_write(out, diag->native_operation);
        fputc('\n', out);
    }
    bool origin = false;
    for (size_t i = frame_count; i > 0; --i) {
        DiagnosticFrame frame = frames[i - 1];
        if (frame.async_origin && !origin) {
            fputs("  asynchronous origin:\n", out);
            origin = true;
        }
        fputs("  at ", out);
        text_write(out, frame.function);
        fputs(" (", out);
        text_location(out, frame.source, frame.span.start);
        fputs(")\n", out);
    }
}

void diagnostic_write(FILE *out, DiagnosticStyle style, const Diagnostic *diag,
                      const DiagnosticFrame *frames, size_t frame_count)
{
    if (!diag->code) {
        return;
    }
    if (style.json) {
        write_json(out, diag, frames, frame_count);
    } else {
        write_text(out, style, diag, frames, frame_count);
    }
}

void diagnostic_print(FILE *out, const Diagnostic *diag)
{
    diagnostic_write(out, (DiagnosticStyle){0}, diag, NULL, 0);
}
