#include "lexer.h"
#include "numeric_literal.h"

static const char *const token_names[] = {
    [TOK_ERROR] = "invalid token", [TOK_EOF] = "end of file", [TOK_NAME] = "identifier",
    [TOK_INTEGER] = "integer", [TOK_DECIMAL] = "decimal", [TOK_STRING] = "string",
    [TOK_COLOR_LITERAL] = "color",
    [TOK_STRING_START] = "interpolated string", [TOK_STRING_MIDDLE] = "string interpolation",
    [TOK_STRING_END] = "end of interpolated string",
    [TOK_CONST] = "const", [TOK_FN] = "fn", [TOK_IF] = "if", [TOK_THEN] = "then",
    [TOK_ELSE] = "else", [TOK_END] = "end", [TOK_FOR] = "for", [TOK_IN] = "in",
    [TOK_REVERSE] = "reverse", [TOK_STEP] = "step", [TOK_BREAK] = "break",
    [TOK_CONTINUE] = "continue", [TOK_RETURN] = "return", [TOK_IMPORT] = "import",
    [TOK_AS] = "as", [TOK_EXPORT] = "export", [TOK_TRUE] = "true",
    [TOK_FALSE] = "false", [TOK_NIL] = "nil", [TOK_AND] = "and", [TOK_OR] = "or",
    [TOK_NOT] = "not", [TOK_TRY] = "try", [TOK_CATCH] = "catch", [TOK_THROW] = "throw",
    [TOK_DEFER] = "defer", [TOK_AWAIT] = "await", [TOK_SIGNAL] = "signal",
    [TOK_SWITCH] = "switch", [TOK_CASE] = "case",
    [TOK_LPAREN] = "(", [TOK_RPAREN] = ")",
    [TOK_LBRACKET] = "[", [TOK_RBRACKET] = "]", [TOK_LBRACE] = "{",
    [TOK_RBRACE] = "}", [TOK_COMMA] = ",", [TOK_DOT] = ".", [TOK_RANGE] = "..",
    [TOK_COLON] = ":", [TOK_DECLARE] = ":=", [TOK_ARROW] = "->", [TOK_ASSIGN] = "=",
    [TOK_EQ] = "==", [TOK_NE] = "!=", [TOK_LT] = "<", [TOK_LE] = "<=", [TOK_GT] = ">",
    [TOK_GE] = ">=", [TOK_PLUS] = "+", [TOK_MINUS] = "-", [TOK_STAR] = "*",
    [TOK_SLASH] = "/", [TOK_PERCENT] = "%", [TOK_BIT_AND] = "&", [TOK_BIT_OR] = "|",
    [TOK_BIT_XOR] = "^", [TOK_BIT_NOT] = "~", [TOK_SHL] = "<<", [TOK_SHR] = ">>",
    [TOK_PLUS_SET] = "+=", [TOK_MINUS_SET] = "-=", [TOK_STAR_SET] = "*=",
    [TOK_SLASH_SET] = "/=", [TOK_PERCENT_SET] = "%=", [TOK_AND_SET] = "&=",
    [TOK_OR_SET] = "|=", [TOK_XOR_SET] = "^=", [TOK_SHL_SET] = "<<=", [TOK_SHR_SET] = ">>=",
};

const char *token_name(TokenKind kind)
{
    return token_names[kind];
}

Text token_text(const Source *source, Token token)
{
    return (Text){source->data + token.span.start, token.span.end - token.span.start};
}

static char peek(const Lexer *lexer)
{
    return lexer->cursor < lexer->source->length ? lexer->source->data[lexer->cursor] : '\0';
}

static bool take(Lexer *lexer, char c)
{
    if (peek(lexer) != c) {
        return false;
    }
    ++lexer->cursor;
    return true;
}

static bool letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

static Token color_token(Lexer *lexer, size_t start)
{
    char c;
    while (digit(c = peek(lexer)) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) {
        ++lexer->cursor;
    }
    Span span = {start, lexer->cursor};
    if (span.end - span.start != 7 && span.end - span.start != 9) {
        diagnostic_set(lexer->diag, lexer->source, span, "BL1002",
                       "color literal requires six or eight hexadecimal digits");
        return (Token){TOK_ERROR, span};
    }
    return (Token){TOK_COLOR_LITERAL, span};
}

static Token number(Lexer *lexer, size_t start)
{
    Token token = numeric_literal_scan((Text){lexer->source->data + start, lexer->source->length - start});
    lexer->cursor = start + token.span.end;
    token.span = (Span){start, lexer->cursor};
    if (token.kind == TOK_ERROR) {
        diagnostic_set(lexer->diag, lexer->source, token.span, "BL1002", "decimal exponent requires a digit");
    }
    return token;
}

static Token quoted(Lexer *lexer, size_t start, bool continuation)
{
    while (peek(lexer) && peek(lexer) != '\n' && peek(lexer) != '\r') {
        if (take(lexer, '"')) {
            if (continuation) {
                --lexer->interpolation_depth;
                return (Token){TOK_STRING_END, {start, lexer->cursor}};
            }
            return (Token){TOK_STRING, {start, lexer->cursor}};
        }
        if (take(lexer, '{')) {
            if (continuation) {
                return (Token){TOK_STRING_MIDDLE, {start, lexer->cursor}};
            }
            if (lexer->interpolation_depth >=
                sizeof lexer->interpolation_braces / sizeof *lexer->interpolation_braces) {
                diagnostic_set(lexer->diag, lexer->source, (Span){start, lexer->cursor}, "BL1003",
                               "interpolation nesting exceeds 128");
                return (Token){TOK_ERROR, {start, lexer->cursor}};
            }
            lexer->interpolation_braces[lexer->interpolation_depth++] = 0;
            return (Token){TOK_STRING_START, {start, lexer->cursor}};
        }
        if (take(lexer, '\\')) {
            if (!peek(lexer) || peek(lexer) == '\n' || peek(lexer) == '\r') {
                break;
            }
        }
        ++lexer->cursor;
    }
    diagnostic_set(lexer->diag, lexer->source, (Span){start, lexer->cursor}, "BL1002",
                   "unterminated double-quoted string");
    return (Token){TOK_ERROR, {start, lexer->cursor}};
}

static void skip_trivia(Lexer *lexer)
{
    for (;;) {
        switch (peek(lexer)) {
        case ' ': case '\t': case '\r': case '\n':
            ++lexer->cursor;
            break;
        case '/':
            if (lexer->cursor + 1 >= lexer->source->length ||
                lexer->source->data[lexer->cursor + 1] != '/') {
                return;
            }
            lexer->cursor += 2;
            while (peek(lexer) && peek(lexer) != '\n') {
                ++lexer->cursor;
            }
            break;
        default:
            return;
        }
    }
}

Token lexer_next(Lexer *lexer)
{
    skip_trivia(lexer);
    size_t start = lexer->cursor;
    char c = peek(lexer);
    if (!c) {
        if (lexer->interpolation_depth) {
            diagnostic_set(lexer->diag, lexer->source, (Span){start, start}, "BL1002",
                           "expected '}' to finish string interpolation");
            return (Token){TOK_ERROR, {start, start}};
        }
        return (Token){TOK_EOF, {start, start}};
    }
    ++lexer->cursor;
    if (letter(c)) {
        while (letter(peek(lexer)) || digit(peek(lexer))) {
            ++lexer->cursor;
        }
        Token token = {TOK_NAME, {start, lexer->cursor}};
        Text word = token_text(lexer->source, token);
        for (TokenKind kind = TOK_CONST; kind <= TOK_CASE; ++kind) {
            if (text_equal(word, text_from_cstr(token_name(kind)))) {
                token.kind = kind;
                break;
            }
        }
        return token;
    }
    if (digit(c)) {
        return number(lexer, start);
    }
    TokenKind kind;
    switch (c) {
    case '"': return quoted(lexer, start, false);
    case '#': return color_token(lexer, start);
    case '(': kind = TOK_LPAREN; break;
    case ')': kind = TOK_RPAREN; break;
    case '[': kind = TOK_LBRACKET; break;
    case ']': kind = TOK_RBRACKET; break;
    case '{':
        if (lexer->interpolation_depth) {
            ++lexer->interpolation_braces[lexer->interpolation_depth - 1];
        }
        kind = TOK_LBRACE;
        break;
    case '}':
        if (lexer->interpolation_depth) {
            size_t *braces = &lexer->interpolation_braces[lexer->interpolation_depth - 1];
            if (!*braces) {
                return quoted(lexer, start, true);
            }
            --*braces;
        }
        kind = TOK_RBRACE;
        break;
    case ',': kind = TOK_COMMA; break;
    case '.': kind = take(lexer, '.') ? TOK_RANGE : TOK_DOT; break;
    case ':': kind = take(lexer, '=') ? TOK_DECLARE : TOK_COLON; break;
    case '=': kind = take(lexer, '=') ? TOK_EQ : TOK_ASSIGN; break;
    case '!': kind = take(lexer, '=') ? TOK_NE : TOK_ERROR; break;
    case '+': kind = take(lexer, '=') ? TOK_PLUS_SET : TOK_PLUS; break;
    case '-':
        kind = take(lexer, '>') ? TOK_ARROW : (take(lexer, '=') ? TOK_MINUS_SET : TOK_MINUS);
        break;
    case '*': kind = take(lexer, '=') ? TOK_STAR_SET : TOK_STAR; break;
    case '/': kind = take(lexer, '=') ? TOK_SLASH_SET : TOK_SLASH; break;
    case '%': kind = take(lexer, '=') ? TOK_PERCENT_SET : TOK_PERCENT; break;
    case '&': kind = take(lexer, '=') ? TOK_AND_SET : TOK_BIT_AND; break;
    case '|': kind = take(lexer, '=') ? TOK_OR_SET : TOK_BIT_OR; break;
    case '^': kind = take(lexer, '=') ? TOK_XOR_SET : TOK_BIT_XOR; break;
    case '~': kind = TOK_BIT_NOT; break;
    case '<':
        kind = take(lexer, '<') ? (take(lexer, '=') ? TOK_SHL_SET : TOK_SHL)
                               : (take(lexer, '=') ? TOK_LE : TOK_LT);
        break;
    case '>':
        kind = take(lexer, '>') ? (take(lexer, '=') ? TOK_SHR_SET : TOK_SHR)
                               : (take(lexer, '=') ? TOK_GE : TOK_GT);
        break;
    default: kind = TOK_ERROR; break;
    }
    if (kind == TOK_ERROR) {
        size_t width = utf8_width(lexer->source->data + start, lexer->source->length - start);
        lexer->cursor = start + (width ? width : 1);
        diagnostic_set(lexer->diag, lexer->source, (Span){start, lexer->cursor}, "BL1002",
                       "unexpected character");
    }
    return (Token){kind, {start, lexer->cursor}};
}

bool string_decode(const Source *source, Token token, Arena *arena, Diagnostic *diag, Text *result)
{
    char *bytes = arena_alloc(arena, token.span.end - token.span.start);
    if (!bytes) {
        diagnostic_set(diag, source, token.span, "BL0001", "out of memory");
        return false;
    }
    size_t length = 0;
    for (size_t i = token.span.start + 1; i < token.span.end - 1; ++i) {
        char c = source->data[i];
        if (c == '{' || c == '}') {
            diagnostic_set(diag, source, (Span){i, i + 1}, "BL1002",
                           "escape a literal brace with a backslash");
            return false;
        }
        if (c == '\\') {
            switch (source->data[++i]) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '{': c = '{'; break;
            case '}': c = '}'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            default:
                diagnostic_set(diag, source, (Span){i - 1, i + 1}, "BL1002",
                               "unknown string escape");
                return false;
            }
        }
        bytes[length++] = c;
    }
    bytes[length] = '\0';
    *result = (Text){bytes, length};
    return true;
}
