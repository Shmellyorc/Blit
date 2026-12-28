#ifndef BLIT_LEXER_H
#define BLIT_LEXER_H

#include "source.h"

typedef enum {
    TOK_ERROR, TOK_EOF, TOK_NAME, TOK_INTEGER, TOK_DECIMAL, TOK_STRING, TOK_COLOR_LITERAL,
    TOK_STRING_START, TOK_STRING_MIDDLE, TOK_STRING_END,
    TOK_CONST, TOK_FN, TOK_IF, TOK_THEN, TOK_ELSE, TOK_END, TOK_FOR, TOK_IN,
    TOK_REVERSE, TOK_STEP, TOK_BREAK, TOK_CONTINUE, TOK_RETURN, TOK_IMPORT,
    TOK_AS, TOK_EXPORT, TOK_TRUE, TOK_FALSE, TOK_NIL, TOK_AND, TOK_OR, TOK_NOT,
    TOK_TRY, TOK_CATCH, TOK_THROW, TOK_DEFER, TOK_AWAIT, TOK_SIGNAL, TOK_SWITCH, TOK_CASE, TOK_USING,
    TOK_LPAREN, TOK_RPAREN, TOK_LBRACKET, TOK_RBRACKET, TOK_LBRACE, TOK_RBRACE,
    TOK_COMMA, TOK_DOT, TOK_RANGE, TOK_COLON, TOK_DECLARE, TOK_ARROW,
    TOK_ASSIGN, TOK_EQ, TOK_NE, TOK_LT, TOK_LE, TOK_GT, TOK_GE,
    TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_PERCENT,
    TOK_BIT_AND, TOK_BIT_OR, TOK_BIT_XOR, TOK_BIT_NOT, TOK_SHL, TOK_SHR,
    TOK_PLUS_SET, TOK_MINUS_SET, TOK_STAR_SET, TOK_SLASH_SET, TOK_PERCENT_SET,
    TOK_AND_SET, TOK_OR_SET, TOK_XOR_SET, TOK_SHL_SET, TOK_SHR_SET,
} TokenKind;

typedef struct {
    TokenKind kind;
    Span span;
} Token;

typedef struct {
    const Source *source;
    Diagnostic *diag;
    size_t cursor;
    size_t interpolation_depth;
    size_t interpolation_braces[128];
} Lexer;

// The destination parameter of pathfinding calls is named "end".
// It is a label only when followed by '=' in a call argument list.
static inline bool token_argument_label(TokenKind kind)
{
    return kind == TOK_NAME || kind == TOK_END;
}

Token lexer_next(Lexer *lexer);
bool lexer_next_is_colon(Lexer *lexer);
Text token_text(const Source *source, Token token);
const char *token_name(TokenKind kind);
bool string_decode(const Source *source, Token token, Arena *arena, Diagnostic *diag, Text *result);

#endif
