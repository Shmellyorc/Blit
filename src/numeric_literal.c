#include "numeric_literal.h"

static bool digit_at(Text text, size_t index)
{
    return index < text.length && text.data[index] >= '0' && text.data[index] <= '9';
}

Token numeric_literal_scan(Text text)
{
    if (!digit_at(text, 0)) {
        return (Token){TOK_ERROR, {0, 0}};
    }
    size_t end = 1;
    while (digit_at(text, end)) {
        ++end;
    }
    TokenKind kind = TOK_INTEGER;
    if (end < text.length && text.data[end] == '.' && digit_at(text, end + 1)) {
        kind = TOK_DECIMAL;
        end += 2;
        while (digit_at(text, end)) {
            ++end;
        }
    }
    if (end < text.length && (text.data[end] == 'e' || text.data[end] == 'E')) {
        ++end;
        if (end < text.length && (text.data[end] == '+' || text.data[end] == '-')) {
            ++end;
        }
        if (!digit_at(text, end)) {
            return (Token){TOK_ERROR, {0, end}};
        }
        kind = TOK_DECIMAL;
        while (digit_at(text, end)) {
            ++end;
        }
    }
    return (Token){kind, {0, end}};
}
