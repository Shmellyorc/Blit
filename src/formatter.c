#include "formatter.h"
#include "ast.h"
#include "string_value.h"

#include <stdlib.h>

typedef struct {
    size_t offset;
    int delta;
} IndentEvent;

typedef struct {
    const Source *source;
    StringBuilder output;
    FormatOptions options;
    IndentEvent *events;
    size_t event_count;
    size_t next_event;
    size_t block_depth;
    size_t group_depth;
    unsigned pending_lines;
    bool wrote_content;
} Formatter;

static int compare_events(const void *left, const void *right)
{
    size_t a = ((const IndentEvent *)left)->offset;
    size_t b = ((const IndentEvent *)right)->offset;
    return (a > b) - (a < b);
}

static int compare_spans(const void *left, const void *right)
{
    size_t a = ((const Span *)left)->start;
    size_t b = ((const Span *)right)->start;
    return (a > b) - (a < b);
}

static IndentEvent *make_events(const SyntaxSpans *blocks, size_t *count)
{
    if (!blocks->count || blocks->count > SIZE_MAX / 2 / sizeof(IndentEvent)) {
        return NULL;
    }
    IndentEvent *events = malloc(blocks->count * 2 * sizeof *events);
    if (events) {
        for (size_t i = 0; i < blocks->count; ++i) {
            Span block = blocks->data[i];
            if (block.start < block.end) {
                events[(*count)++] = (IndentEvent){block.start, 1};
                events[(*count)++] = (IndentEvent){block.end, -1};
            }
        }
        qsort(events, *count, sizeof *events, compare_events);
    }
    return events;
}

static bool append_repeat(StringBuilder *output, Text text, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (!string_builder_append(output, text)) {
            return false;
        }
    }
    return true;
}

static bool begin_content(Formatter *fmt, size_t offset, bool gap)
{
    while (fmt->next_event < fmt->event_count && fmt->events[fmt->next_event].offset <= offset) {
        if (fmt->events[fmt->next_event++].delta > 0) {
            ++fmt->block_depth;
        } else {
            --fmt->block_depth;
        }
    }
    bool ok = true;
    if (fmt->pending_lines || !fmt->wrote_content) {
        size_t depth = fmt->block_depth + fmt->group_depth;
        Text indent = fmt->options.tabs ? text_from_cstr("\t") :
            (Text){"                ", fmt->options.indent_width};
        ok = (!fmt->wrote_content ||
              append_repeat(&fmt->output, text_from_cstr("\n"), fmt->pending_lines)) &&
             append_repeat(&fmt->output, indent, depth);
    } else if (gap) {
        ok = string_builder_append(&fmt->output, text_from_cstr(" "));
    }
    fmt->pending_lines = 0;
    fmt->wrote_content = true;
    return ok;
}

static bool write_trivia(Formatter *fmt, Token previous, Token next)
{
    size_t offset = previous.span.end;
    size_t end = next.span.start;
    const char *data = fmt->source->data;
    while (offset < end) {
        if (data[offset] == '/') {
            size_t stop = offset + 2;
            while (stop < end && data[stop] != '\n') {
                ++stop;
            }
            size_t comment_end = stop;
            if (comment_end > offset && data[comment_end - 1] == '\r') {
                --comment_end;
            }
            if (!begin_content(fmt, offset, true) ||
                !string_builder_append(&fmt->output, (Text){data + offset, comment_end - offset})) {
                return false;
            }
            offset = stop;
        } else {
            // A lone CR separates dictionary entries and region markers.
            // Only LF splits an else-if into separate conditional blocks.
            bool cr = data[offset] == '\r' && (offset + 1 == end || data[offset + 1] != '\n') &&
                      !(previous.kind == TOK_ELSE && next.kind == TOK_IF);
            if ((data[offset] == '\n' || cr) && fmt->pending_lines < 2) {
                ++fmt->pending_lines;
            }
            ++offset;
        }
    }
    return true;
}

static bool closing(TokenKind kind)
{
    return kind == TOK_RPAREN || kind == TOK_RBRACKET || kind == TOK_RBRACE;
}

static bool opening(TokenKind kind)
{
    return kind == TOK_LPAREN || kind == TOK_LBRACKET || kind == TOK_LBRACE;
}

static bool suffix_base(TokenKind kind)
{
    switch (kind) {
    case TOK_NAME: case TOK_INTEGER: case TOK_DECIMAL: case TOK_COLOR_LITERAL:
    case TOK_STRING: case TOK_STRING_END: case TOK_TRUE: case TOK_FALSE: case TOK_NIL:
        return true;
    default:
        return closing(kind);
    }
}

static bool needs_space(TokenKind previous, TokenKind current, bool prefix)
{
    if (previous == TOK_EOF || current == TOK_COMMA || current == TOK_DOT || previous == TOK_DOT ||
        current == TOK_RPAREN || current == TOK_RBRACKET || previous == TOK_LPAREN ||
        previous == TOK_LBRACKET || previous == TOK_STRING_START || previous == TOK_STRING_MIDDLE ||
        current == TOK_STRING_MIDDLE || current == TOK_STRING_END ||
        (previous == TOK_LBRACE && current == TOK_RBRACE)) {
        return false;
    }
    if (prefix && previous != TOK_NOT) {
        return current == previous;
    }
    if ((current == TOK_LBRACKET || current == TOK_LPAREN) && suffix_base(previous)) {
        return false;
    }
    return current != TOK_LPAREN || previous != TOK_FN;
}

static bool write_tokens(Formatter *fmt, const SourceLayout *layout, Diagnostic *diag)
{
    Lexer lexer = {.source = fmt->source, .diag = diag};
    Token previous = {TOK_EOF, {0, 0}};
    bool prefix = false;
    size_t operator_index = 0;
    size_t receiver_index = 0;
    for (;;) {
        Token token = lexer_next(&lexer);
        if (token.kind == TOK_ERROR || !write_trivia(fmt, previous, token)) {
            return false;
        }
        if (token.kind == TOK_EOF) {
            return !fmt->wrote_content || string_builder_append(&fmt->output, text_from_cstr("\n"));
        }
        if (closing(token.kind) || token.kind == TOK_STRING_END || token.kind == TOK_STRING_MIDDLE) {
            --fmt->group_depth;
        }
        bool receiver_modifier = receiver_index < layout->receiver_modifiers.count &&
                                 layout->receiver_modifiers.data[receiver_index].start == token.span.start;
        if (receiver_modifier) ++receiver_index;
        if (!begin_content(fmt, token.span.start, receiver_modifier || needs_space(previous.kind, token.kind, prefix)) ||
            !string_builder_append(&fmt->output, token_text(fmt->source, token))) {
            return false;
        }
        if (opening(token.kind) || token.kind == TOK_STRING_START || token.kind == TOK_STRING_MIDDLE) {
            ++fmt->group_depth;
        }
        prefix = operator_index < layout->prefix_operators.count &&
                 layout->prefix_operators.data[operator_index].start == token.span.start;
        if (prefix) {
            ++operator_index;
        }
        previous = token;
    }
}

static bool same_tokens(const Source *original, const Source *formatted)
{
    Diagnostic original_diag = {0}, formatted_diag = {0};
    Lexer a = {.source = original, .diag = &original_diag};
    Lexer b = {.source = formatted, .diag = &formatted_diag};
    for (;;) {
        Token left = lexer_next(&a), right = lexer_next(&b);
        if (left.kind != right.kind || left.kind == TOK_ERROR ||
            !text_equal(token_text(original, left), token_text(formatted, right))) {
            return false;
        }
        if (left.kind == TOK_EOF) {
            return true;
        }
    }
}

bool format_source(const Source *source, FormatOptions options, Diagnostic *diag, Value *formatted)
{
    if (options.indent_width < 1 || options.indent_width > 16) {
        diagnostic_set(diag, source, (Span){0}, "BL6001", "indent width must be between 1 and 16");
        return false;
    }
    SourceLayout layout = {0};
    Arena arena = {0};
    Types types = {0};
    Node *statements = NULL;
    bool ok = parse_source_options(source, &arena, &types, diag, &statements, (SourceParseOptions){.layout = &layout});
    types_destroy(&types);
    arena_destroy(&arena);
    Formatter fmt = {.source = source, .options = options};
    if (ok) {
        fmt.events = make_events(&layout.blocks, &fmt.event_count);
        if (layout.prefix_operators.count) {
            qsort(layout.prefix_operators.data, layout.prefix_operators.count,
                  sizeof *layout.prefix_operators.data, compare_spans);
        }
        ok = (!layout.blocks.count || fmt.events) && write_tokens(&fmt, &layout, diag);
    }
    free(fmt.events);
    free(layout.blocks.data);
    free(layout.prefix_operators.data);
    free(layout.receiver_modifiers.data);
    if (!ok) {
        string_builder_destroy(&fmt.output);
        diagnostic_set(diag, source, (Span){0}, "BL0001", "cannot allocate formatted source");
        return false;
    }
    Value output = string_builder_finish(&fmt.output);
    Text text = value_string_text(output);
    Source check = {.path = source->path, .data = text.data, .length = text.length};
    if (!same_tokens(source, &check)) {
        value_release(output);
        diagnostic_set(diag, source, (Span){0}, "BL6001", "formatting changed the token stream");
        return false;
    }
    *formatted = output;
    return true;
}
