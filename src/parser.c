#include "ast.h"

#include <string.h>

typedef struct {
    Lexer lexer;
    Arena *arena;
    Types *types;
    SourceLayout *layout;
    BuiltinTypeUses *builtin_types;
    Token previous;
    Token current;
    Token next;
    unsigned depth;
    unsigned block_depth;
    unsigned region_depth;
    bool probing_field;
    bool recover_syntax;
} Parser;

enum { MAX_SYNTAX_DEPTH = 128 };

static Node *expression(Parser *parser, unsigned precedence);
static Node *field_expression(Parser *parser, unsigned precedence, bool dictionary_value);
static Node *block(Parser *parser);

static void *allocate(Parser *parser, size_t size)
{
    void *result = arena_alloc(parser->arena, size);
    if (!result) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span,
                       "BL0001", "out of memory");
    }
    return result;
}

static Node *node(Parser *parser, NodeKind kind, Span span)
{
    Node *result = allocate(parser, sizeof *result);
    if (result) {
        result->kind = kind;
        result->span = span;
        result->height = 1;
    }
    return result;
}

static bool expression_height(Parser *parser, Node *result, const Node *child)
{
    if (result->height <= child->height) {
        result->height = child->height + 1;
    }
    if (result->height > MAX_SYNTAX_DEPTH) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, result->span, "BL1003",
                       "expression nesting exceeds %d", MAX_SYNTAX_DEPTH);
        return false;
    }
    return true;
}

static Token advance(Parser *parser)
{
    Token token = parser->current;
    parser->previous = token;
    parser->current = parser->next;
    parser->next = lexer_next(&parser->lexer);
    return token;
}

static bool match(Parser *parser, TokenKind kind)
{
    if (parser->current.kind != kind) {
        return false;
    }
    advance(parser);
    return true;
}

static bool expect(Parser *parser, TokenKind kind)
{
    if (match(parser, kind)) {
        return true;
    }
    if (parser->recover_syntax && kind == TOK_END && parser->current.kind == TOK_EOF) {
        parser->previous = parser->current;
        return true;
    }
    diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span, "BL1003",
                   "expected '%s', found '%s'", token_name(kind), token_name(parser->current.kind));
    return false;
}

static bool starts_receiver_modifier(Parser *parser)
{
    return parser->current.kind == TOK_LPAREN && parser->next.kind == TOK_NAME &&
           lexer_next_is_colon(&parser->lexer);
}

static Text spelling(Parser *parser, Token token)
{
    return token_text(parser->lexer.source, token);
}

static Type parse_type_inner(Parser *parser, bool function_result, bool dict_argument, unsigned depth)
{
    Token token = parser->current;
    if (depth >= MAX_SYNTAX_DEPTH) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, token.span, "BL1003",
                       "type nesting exceeds %d", MAX_SYNTAX_DEPTH);
        return TYPE_INFER;
    }
    Text name = spelling(parser, token);
    for (Type type = TYPE_ANY; parser->next.kind != TOK_DOT && type < TYPE_BUILTIN_COUNT; ++type) {
        if ((dict_argument || type != TYPE_ENUM) && types_known(NULL, type) &&
            text_equal(name, text_from_cstr(type_name(type))) &&
            (function_result || type != TYPE_VOID)) {
            advance(parser);
            if (parser->builtin_types && !VECTOR_PUSH(parser->builtin_types, ((BuiltinTypeUse){token.span, type}))) {
                diagnostic_set(parser->lexer.diag, parser->lexer.source, token.span, "BL0001",
                               "cannot record built-in type location");
                return TYPE_INFER;
            }
            if ((type == TYPE_ARRAY || type == TYPE_DICT) && match(parser, TOK_LBRACKET)) {
                Type key = TYPE_INFER;
                if (type == TYPE_DICT) {
                    key = parse_type_inner(parser, false, true, depth + 1);
                    if (key == TYPE_INFER || !expect(parser, TOK_COMMA)) {
                        return TYPE_INFER;
                    }
                }
                Type element = parse_type_inner(parser, false, type == TYPE_DICT, depth + 1);
                if (element == TYPE_INFER || !expect(parser, TOK_RBRACKET)) {
                    return TYPE_INFER;
                }
                type = type == TYPE_ARRAY ? types_array(parser->types, element) :
                                            types_dict(parser->types, key, element);
                if (type == TYPE_INFER) {
                    diagnostic_set(parser->lexer.diag, parser->lexer.source, token.span, "BL0001",
                                   "cannot allocate collection type");
                }
            }
            return type;
        }
    }
    if (token.kind == TOK_NAME) {
        advance(parser);
        TypeReference reference = {.name = name, .span = token.span};
        if (match(parser, TOK_DOT)) {
            if (!expect(parser, TOK_NAME)) {
                return TYPE_INFER;
            }
            reference.qualifier = reference.name;
            reference.name = spelling(parser, parser->previous);
            reference.span.end = parser->previous.span.end;
        }
        Type type = types_reference(parser->types, reference);
        if (type == TYPE_INFER) {
            diagnostic_set(parser->lexer.diag, parser->lexer.source, token.span, "BL0001",
                           "cannot allocate type reference");
        }
        return type;
    }
    diagnostic_set(parser->lexer.diag, parser->lexer.source, token.span, "BL2001",
                   "expected a %s type", function_result ? "return" : "value");
    return TYPE_INFER;
}

static Type parse_type(Parser *parser, bool function_result)
{
    return parse_type_inner(parser, function_result, false, 0);
}

static Node *signal_value(Parser *parser, Token start, Token name)
{
    Node *result = node(parser, AST_SIGNAL, (Span){start.span.start, name.span.end});
    if (!result) {
        return NULL;
    }
    result->as.signal.name = spelling(parser, name);
    if (!match(parser, TOK_LPAREN)) {
        return result;
    }
    Parameter **tail = &result->as.signal.parameters;
    if (parser->current.kind != TOK_RPAREN) {
        do {
            if (!expect(parser, TOK_NAME)) {
                return NULL;
            }
            Parameter *param = allocate(parser, sizeof *param);
            if (!param) {
                return NULL;
            }
            param->name = spelling(parser, parser->previous);
            param->span = parser->previous.span;
            param->type = match(parser, TOK_COLON) ? parse_type(parser, false) : TYPE_ANY;
            if (param->type == TYPE_INFER) {
                return NULL;
            }
            *tail = param;
            tail = &param->next;
        } while (match(parser, TOK_COMMA));
    }
    if (!expect(parser, TOK_RPAREN)) {
        return NULL;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *signal_declaration(Parser *parser, Token start, bool exported)
{
    if (!expect(parser, TOK_NAME)) {
        return NULL;
    }
    Token name = parser->previous;
    Node *value = signal_value(parser, start, name);
    if (!value) {
        return NULL;
    }
    Node *result = node(parser, AST_DECLARATION, value->span);
    if (result) {
        result->as.declaration.name = spelling(parser, name);
        result->as.declaration.name_span = name.span;
        result->as.declaration.type = TYPE_SIGNAL;
        result->as.declaration.initializer = value;
        result->as.declaration.constant = true;
        result->as.declaration.exported = exported;
    }
    return result;
}

static Parameter *function_parameter(Parser *parser, bool typed)
{
    if (!expect(parser, TOK_NAME)) return NULL;
    Token name = parser->previous;
    Parameter *param = allocate(parser, sizeof *param);
    if (!param) return NULL;
    param->name = spelling(parser, name);
    param->span = name.span;
    if (typed && parser->current.kind != TOK_COLON) {
        expect(parser, TOK_COLON);
        return NULL;
    }
    param->type = match(parser, TOK_COLON) ? parse_type(parser, false) : TYPE_ANY;
    return param->type == TYPE_INFER ? NULL : param;
}

static Node *function(Parser *parser, Token start, bool named, bool exported, bool receiver)
{
    Node *result = node(parser, AST_FN, start.span);
    if (!result) {
        return NULL;
    }
    Parameter **tail = &result->as.function.parameters;
    if (receiver) {
        if (!expect(parser, TOK_LPAREN)) return NULL;
        if (parser->layout && !VECTOR_PUSH(&parser->layout->receiver_modifiers, parser->previous.span)) {
            diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->previous.span, "BL0001",
                           "cannot record receiver location");
            return NULL;
        }
        Parameter *parameter = function_parameter(parser, true);
        if (!parameter || !expect(parser, TOK_RPAREN) || !expect(parser, TOK_FN)) return NULL;
        result->as.function.receiver = true;
        *tail = parameter;
        tail = &parameter->next;
    }
    if (named) {
        if (!expect(parser, TOK_NAME)) {
            return NULL;
        }
        result->as.function.name = spelling(parser, parser->previous);
        result->as.function.name_span = parser->previous.span;
        if (!receiver && match(parser, TOK_DOT)) {
            result->as.function.owner = result->as.function.name;
            result->as.function.owner_span = result->as.function.name_span;
            if (!expect(parser, TOK_NAME)) {
                return NULL;
            }
            result->as.function.name = spelling(parser, parser->previous);
            result->as.function.name_span = parser->previous.span;
        }
    }
    result->as.function.exported = exported;
    if (!expect(parser, TOK_LPAREN)) {
        return NULL;
    }
    if (parser->current.kind != TOK_RPAREN) {
        bool defaults = false;
        do {
            Parameter *param = function_parameter(parser, false);
            if (!param) return NULL;
            if (match(parser, TOK_ASSIGN)) {
                param->default_value = expression(parser, 1);
                if (!param->default_value) return NULL;
                defaults = true;
            } else if (defaults) {
                diagnostic_set(parser->lexer.diag, parser->lexer.source, param->span, "BL1001",
                               "required parameter '%.*s' must precede parameters with defaults",
                               (int)param->name.length, param->name.data);
                return NULL;
            }
            *tail = param;
            tail = &param->next;
        } while (match(parser, TOK_COMMA));
    }
    if (!expect(parser, TOK_RPAREN)) {
        return NULL;
    }
    result->as.function.implicit_result = !match(parser, TOK_ARROW);
    result->as.function.result = result->as.function.implicit_result ? TYPE_ANY : parse_type(parser, true);
    if (result->as.function.result == TYPE_INFER) {
        return NULL;
    }
    result->as.function.body = block(parser);
    if (!expect(parser, TOK_END)) {
        return NULL;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static unsigned binding_power(TokenKind kind)
{
    switch (kind) {
    case TOK_OR: return 1;
    case TOK_AND: return 2;
    case TOK_EQ: case TOK_NE: return 3;
    case TOK_LT: case TOK_LE: case TOK_GT: case TOK_GE: return 4;
    case TOK_BIT_OR: return 5;
    case TOK_BIT_XOR: return 6;
    case TOK_BIT_AND: return 7;
    case TOK_SHL: case TOK_SHR: return 8;
    case TOK_PLUS: case TOK_MINUS: return 9;
    case TOK_STAR: case TOK_SLASH: case TOK_PERCENT: return 10;
    default: return 0;
    }
}

static Node *string_literal(Parser *parser, Token token)
{
    Node *result = node(parser, AST_STRING, token.span);
    if (result && string_decode(parser->lexer.source, token, parser->arena,
                                parser->lexer.diag, &result->as.text)) {
        return result;
    }
    return NULL;
}

static Node *interpolation(Parser *parser, Token token)
{
    Node *result = node(parser, AST_INTERPOLATION, token.span);
    if (!result) {
        return NULL;
    }
    Node **tail = &result->as.expression;
    for (;;) {
        Node *fragment = string_literal(parser, token);
        if (!fragment) {
            return NULL;
        }
        *tail = fragment;
        if (token.kind == TOK_STRING_END) {
            result->span.end = token.span.end;
            return result;
        }
        Node *value = expression(parser, 1);
        if (!value || !expression_height(parser, result, value)) {
            return NULL;
        }
        fragment->next = value;
        tail = &value->next;
        if (parser->current.kind != TOK_STRING_MIDDLE && parser->current.kind != TOK_STRING_END) {
            diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span,
                           "BL1003", "expected '}' after interpolated expression");
            return NULL;
        }
        token = advance(parser);
    }
}

static Node *array_literal(Parser *parser, Token start)
{
    Node *result = node(parser, AST_ARRAY, start.span);
    if (!result) {
        return NULL;
    }
    Node **tail = &result->as.expression;
    if (parser->current.kind != TOK_RBRACKET) {
        do {
            Node *item = expression(parser, 1);
            if (!item || !expression_height(parser, result, item)) {
                return NULL;
            }
            *tail = item;
            tail = &item->next;
        } while (match(parser, TOK_COMMA) && parser->current.kind != TOK_RBRACKET);
    }
    if (!expect(parser, TOK_RBRACKET)) {
        return NULL;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *typed_default(Parser *parser, bool dictionary_value)
{
    if (match(parser, TOK_ASSIGN)) {
        return field_expression(parser, 1, dictionary_value);
    }
    return node(parser, AST_DEFAULT, parser->previous.span);
}

static Node *member_access(Parser *parser, Node *object, bool reverse_call)
{
    if (!reverse_call && !expect(parser, TOK_NAME)) {
        return NULL;
    }
    Token name = parser->previous;
    Node *result = node(parser, AST_MEMBER, (Span){object->span.start, name.span.end});
    if (!result || !expression_height(parser, result, object)) {
        return NULL;
    }
    result->as.member.object = object;
    result->as.member.name = spelling(parser, name);
    result->as.member.name_span = name.span;
    return result;
}

static Node *dictionary_literal(Parser *parser, Token start, NodeKind kind)
{
    Node *result = node(parser, kind, start.span);
    if (!result) {
        return NULL;
    }
    Field **tail = &result->as.dictionary.fields;
    while (parser->current.kind != TOK_RBRACE) {
        bool signal = match(parser, TOK_SIGNAL);
        Token field_start = parser->previous;
        Field *field = allocate(parser, sizeof *field);
        if (!field) {
            return NULL;
        }
        if (!signal && kind == AST_RECORD_DEFINITION && match(parser, TOK_USING)) {
            field->span.start = parser->previous.span.start;
            field->type = parse_type(parser, false);
            if (field->type == TYPE_INFER) {
                return NULL;
            }
            field->span.end = parser->previous.span.end;
            *tail = field;
            tail = &field->next;
            match(parser, TOK_COMMA);
            continue;
        }
        Token name = parser->current;
        bool identifier = name.kind == TOK_NAME &&
            (parser->next.kind == TOK_COLON || parser->next.kind == TOK_DECLARE);
        if (signal || kind == AST_RECORD_DEFINITION || identifier) {
            if (!expect(parser, TOK_NAME)) {
                return NULL;
            }
            field->name = spelling(parser, name);
            field->span = name.span;
        } else {
            field->key = expression(parser, 1);
            if (!field->key || !expression_height(parser, result, field->key)) {
                return NULL;
            }
            field->span = field->key->span;
        }
        if (signal) {
            field->type = TYPE_SIGNAL;
            field->value = signal_value(parser, field_start, name);
        } else if (!field->key && match(parser, TOK_COLON)) {
            field->type = parse_type(parser, false);
            if (field->type == TYPE_INFER) {
                return NULL;
            }
            field->value = typed_default(parser, kind == AST_DICT);
        } else {
            if (!expect(parser, TOK_DECLARE)) {
                return NULL;
            }
            field->value = field_expression(parser, 1, kind == AST_DICT);
        }
        if (!field->value || !expression_height(parser, result, field->value)) {
            return NULL;
        }
        *tail = field;
        tail = &field->next;
        match(parser, TOK_COMMA);
    }
    advance(parser);
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *enum_definition(Parser *parser, Token start)
{
    Node *result = node(parser, AST_ENUM_DEFINITION, start.span);
    if (!result) {
        return NULL;
    }
    EnumSyntax **tail = &result->as.members;
    while (parser->current.kind != TOK_RBRACE) {
        if (!expect(parser, TOK_NAME)) {
            return NULL;
        }
        Token token = parser->previous;
        EnumSyntax *member = allocate(parser, sizeof *member);
        if (!member) {
            return NULL;
        }
        member->name = spelling(parser, token);
        member->span = token.span;
        if (match(parser, TOK_ASSIGN)) {
            member->negative = match(parser, TOK_MINUS);
            if (!member->negative) {
                match(parser, TOK_PLUS);
            }
            if (!expect(parser, TOK_INTEGER)) {
                return NULL;
            }
            member->digits = spelling(parser, parser->previous);
            member->span.end = parser->previous.span.end;
        }
        *tail = member;
        tail = &member->next;
        match(parser, TOK_COMMA);
    }
    advance(parser);
    result->span.end = parser->previous.span.end;
    return result;
}

static bool block_boundary(TokenKind kind)
{
    return kind == TOK_END || kind == TOK_ELSE || kind == TOK_CATCH || kind == TOK_CASE;
}

static bool line_break_between(const Source *source, size_t start, size_t stop);

// A variable named dict can still be indexed. A top-level comma inside
// the brackets distinguishes a key/value type pair from a single index.
static bool starts_typed_dictionary(const Parser *parser)
{
    if (parser->current.kind != TOK_NAME || parser->next.kind != TOK_LBRACKET ||
        !text_equal(token_text(parser->lexer.source, parser->current), text_from_cstr("dict"))) {
        return false;
    }
    Lexer lexer = parser->lexer;
    Diagnostic diag = {0};
    lexer.diag = &diag;
    unsigned depth = 1;
    while (depth && depth <= MAX_SYNTAX_DEPTH) {
        Token token = lexer_next(&lexer);
        switch (token.kind) {
        case TOK_NAME: case TOK_FN: case TOK_SIGNAL: case TOK_NIL: case TOK_DOT: break;
        case TOK_LBRACKET: ++depth; break;
        case TOK_RBRACKET: --depth; break;
        case TOK_COMMA: if (depth == 1) return true; break;
        default: return false;
        }
    }
    return false;
}

static Node *prefix(Parser *parser, bool dictionary_value)
{
    // Leave the next declaration and enclosing block delimiters for their owner.
    TokenKind kind = parser->current.kind;
    if (parser->recover_syntax && (block_boundary(kind) ||
        (((kind == TOK_NAME && (parser->next.kind == TOK_DECLARE || parser->next.kind == TOK_COLON)) ||
          (kind == TOK_FN && parser->next.kind == TOK_NAME) || kind == TOK_RETURN || kind == TOK_IF ||
          kind == TOK_FOR || kind == TOK_DEFER || kind == TOK_IMPORT || kind == TOK_EXPORT) &&
         line_break_between(parser->lexer.source, parser->previous.span.end, parser->current.span.start)))) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span, "BL1003",
                       "expected an expression");
        return NULL;
    }
    if (starts_typed_dictionary(parser)) {
        Token start = parser->current;
        Type type = parse_type(parser, false);
        if (type == TYPE_INFER || !expect(parser, TOK_LBRACE)) return NULL;
        Node *literal = dictionary_literal(parser, start, AST_DICT);
        if (literal) literal->as.dictionary.type = type;
        return literal;
    }
    Token token = advance(parser);
    Node *result;
    switch (token.kind) {
    case TOK_INTEGER: case TOK_DECIMAL: case TOK_NAME:
        if (token.kind == TOK_NAME && text_equal(spelling(parser, token), text_from_cstr("enum")) &&
            match(parser, TOK_LBRACE)) {
            return enum_definition(parser, token);
        }
        if (token.kind == TOK_NAME && text_equal(spelling(parser, token), text_from_cstr("dict")) &&
            match(parser, TOK_LBRACE)) {
            return dictionary_literal(parser, token, AST_RECORD_DEFINITION);
        }
        result = node(parser, token.kind == TOK_INTEGER ? AST_INTEGER :
                              token.kind == TOK_DECIMAL ? AST_DECIMAL : AST_NAME, token.span);
        if (result) {
            result->as.text = spelling(parser, token);
        }
        return result;
    case TOK_STRING: return string_literal(parser, token);
    case TOK_COLOR_LITERAL:
        result = node(parser, AST_COLOR, token.span);
        if (result) {
            result->as.text = spelling(parser, token);
        }
        return result;
    case TOK_STRING_START: return interpolation(parser, token);
    case TOK_LBRACKET: return array_literal(parser, token);
    case TOK_LBRACE: return dictionary_literal(parser, token, AST_DICT);
    case TOK_TRUE: case TOK_FALSE:
        result = node(parser, AST_BOOL, token.span);
        if (result) {
            result->as.boolean = token.kind == TOK_TRUE;
        }
        return result;
    case TOK_NIL:
        return node(parser, AST_NIL, token.span);
    case TOK_FN:
        return function(parser, token, false, false, false);
    case TOK_AWAIT: {
        Node *operand = field_expression(parser, 1, dictionary_value);
        if (!operand) {
            return NULL;
        }
        result = node(parser, AST_AWAIT, (Span){token.span.start, operand->span.end});
        if (!result || !expression_height(parser, result, operand)) {
            return NULL;
        }
        result->as.expression = operand;
        return result;
    }
    case TOK_LPAREN:
        result = expression(parser, 1);
        if (!result || !expect(parser, TOK_RPAREN)) {
            return NULL;
        }
        result->span = (Span){token.span.start, parser->previous.span.end};
        return result;
    case TOK_PLUS: case TOK_MINUS: case TOK_NOT: case TOK_BIT_NOT: {
        Node *operand = field_expression(parser, 11, dictionary_value);
        if (!operand) {
            return NULL;
        }
        result = node(parser, AST_UNARY, (Span){token.span.start, operand->span.end});
        if (!result || !expression_height(parser, result, operand)) {
            return NULL;
        }
        result->as.unary.op = token.kind;
        result->as.unary.op_span = token.span;
        result->as.unary.operand = operand;
        if (parser->layout && !VECTOR_PUSH(&parser->layout->prefix_operators, token.span)) {
            diagnostic_set(parser->lexer.diag, parser->lexer.source, token.span, "BL0001",
                           "cannot record prefix operator location");
            return NULL;
        }
        return result;
    }
    default:
        diagnostic_set(parser->lexer.diag, parser->lexer.source, token.span, "BL1003",
                       "expected expression, found '%s'", token_name(token.kind));
        return NULL;
    }
}

static Node *call(Parser *parser, Node *callee)
{
    Node *result = node(parser, AST_CALL, callee->span);
    if (!result || !expression_height(parser, result, callee)) {
        return NULL;
    }
    result->as.call.callee = callee;
    Argument **tail = &result->as.call.arguments;
    bool named = false;
    if (parser->current.kind != TOK_RPAREN) {
        do {
            Argument *arg = allocate(parser, sizeof *arg);
            if (!arg) {
                return NULL;
            }
            if (token_argument_label(parser->current.kind) && parser->next.kind == TOK_ASSIGN) {
                Token name = advance(parser);
                advance(parser);
                arg->name = spelling(parser, name);
                arg->name_span = name.span;
                named = true;
            } else if (named) {
                // A partially typed label can still leave a usable call for editor analysis.
                if (parser->recover_syntax && token_argument_label(parser->current.kind) &&
                    (parser->next.kind == TOK_RPAREN || parser->next.kind == TOK_COMMA || parser->next.kind == TOK_EOF)) {
                    advance(parser);
                    continue;
                }
                diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span,
                               "BL1003", "positional argument follows a named argument");
                return NULL;
            }
            arg->value = expression(parser, 1);
            if (!arg->value) {
                if (parser->recover_syntax && parser->lexer.diag->code &&
                    strcmp(parser->lexer.diag->code, "BL1003") == 0) break;
                return NULL;
            }
            if (!expression_height(parser, result, arg->value)) {
                return NULL;
            }
            *tail = arg;
            tail = &arg->next;
        } while (match(parser, TOK_COMMA));
    }
    if (!expect(parser, TOK_RPAREN) && !parser->recover_syntax) {
        return NULL;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *record_constructor(Parser *parser, Node *callee)
{
    Node *result = node(parser, AST_CALL, callee->span);
    if (!result || !expression_height(parser, result, callee)) {
        return NULL;
    }
    result->as.call.callee = callee;
    result->as.call.record = true;
    Argument **tail = &result->as.call.arguments;
    while (parser->current.kind != TOK_RBRACE) {
        if (!expect(parser, TOK_NAME)) {
            return NULL;
        }
        Token name = parser->previous;
        if (!expect(parser, TOK_ASSIGN)) {
            return NULL;
        }
        Argument *argument = allocate(parser, sizeof *argument);
        if (!argument) {
            return NULL;
        }
        argument->name = spelling(parser, name);
        argument->name_span = name.span;
        argument->value = expression(parser, 1);
        if (!argument->value || !expression_height(parser, result, argument->value)) {
            return NULL;
        }
        *tail = argument;
        tail = &argument->next;
        match(parser, TOK_COMMA);
    }
    result->span.end = advance(parser).span.end;
    return result;
}

static bool line_break_between(const Source *source, size_t start, size_t stop)
{
    return memchr(source->data + start, '\n', stop - start) || memchr(source->data + start, '\r', stop - start);
}

static bool starts_dictionary_entry(Parser *parser, size_t previous_end)
{
    switch (parser->current.kind) {
    case TOK_PLUS: case TOK_MINUS: case TOK_LPAREN: case TOK_LBRACKET: case TOK_LBRACE:
        break;
    default:
        return false;
    }
    const Source *source = parser->lexer.source;
    size_t start = parser->current.span.start;
    if (parser->probing_field || !line_break_between(source, previous_end, start)) {
        return false;
    }
    // A newline can introduce a key or continue the value. Resolve the ambiguity on the new line.
    Arena arena = {0};
    Types types = {0};
    Diagnostic diagnostic = {0};
    Parser probe = *parser;
    probe.arena = &arena;
    probe.types = &types;
    probe.layout = NULL;
    probe.builtin_types = NULL;
    probe.recover_syntax = false;
    probe.lexer.diag = &diagnostic;
    probe.probing_field = true;
    bool entry = expression(&probe, 1) && !diagnostic.code && probe.current.kind == TOK_DECLARE &&
        !line_break_between(source, start, probe.current.span.start);
    types_destroy(&types);
    arena_destroy(&arena);
    return entry;
}

static Node *expression_body(Parser *parser, unsigned precedence, bool dictionary_value)
{
    Node *left = prefix(parser, dictionary_value);
    while (left && !parser->lexer.diag->code) {
        if (dictionary_value && starts_dictionary_entry(parser, left->span.end)) {
            break;
        }
        if (parser->current.kind == TOK_LPAREN) {
            // A typed receiver prefix starts the next declaration. Calls do
            // not accept a colon after an argument name.
            if (starts_receiver_modifier(parser)) break;
            advance(parser);
            left = call(parser, left);
            continue;
        }
        if ((left->kind == AST_NAME || left->kind == AST_MEMBER) && match(parser, TOK_LBRACE)) {
            left = record_constructor(parser, left);
            continue;
        }
        if (match(parser, TOK_DOT)) {
            bool reverse_call = parser->next.kind == TOK_LPAREN && match(parser, TOK_REVERSE);
            left = member_access(parser, left, reverse_call);
            continue;
        }
        if (match(parser, TOK_LBRACKET)) {
            Node *index = expression(parser, 1);
            if (!index || !expect(parser, TOK_RBRACKET)) {
                return NULL;
            }
            Node *result = node(parser, AST_INDEX, (Span){left->span.start, parser->previous.span.end});
            if (!result || !expression_height(parser, result, left) ||
                !expression_height(parser, result, index)) {
                return NULL;
            }
            result->as.index.object = left;
            result->as.index.index = index;
            left = result;
            continue;
        }
        unsigned power = binding_power(parser->current.kind);
        if (power < precedence) {
            break;
        }
        Token op = advance(parser);
        Node *right = field_expression(parser, power + 1, dictionary_value);
        if (!right) {
            return NULL;
        }
        Node *result = node(parser, AST_BINARY, (Span){left->span.start, right->span.end});
        if (!result || !expression_height(parser, result, left) ||
            !expression_height(parser, result, right)) {
            return NULL;
        }
        result->as.binary.op = op.kind;
        result->as.binary.op_span = op.span;
        result->as.binary.left = left;
        result->as.binary.right = right;
        left = result;
    }
    return left;
}

static Node *field_expression(Parser *parser, unsigned precedence, bool dictionary_value)
{
    if (parser->depth == MAX_SYNTAX_DEPTH) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span, "BL1003",
                       "expression nesting exceeds %d", MAX_SYNTAX_DEPTH);
        return NULL;
    }
    ++parser->depth;
    Node *result = expression_body(parser, precedence, dictionary_value);
    --parser->depth;
    return result;
}

static Node *expression(Parser *parser, unsigned precedence)
{
    return field_expression(parser, precedence, false);
}

static Node *declaration(Parser *parser, Token start, bool constant, bool exported)
{
    if (!expect(parser, TOK_NAME)) {
        return NULL;
    }
    Node *result = node(parser, AST_DECLARATION, start.span);
    if (!result) {
        return NULL;
    }
    result->as.declaration.name = spelling(parser, parser->previous);
    result->as.declaration.name_span = parser->previous.span;
    result->as.declaration.constant = constant;
    result->as.declaration.exported = exported;
    Node *value;
    if (match(parser, TOK_COLON)) {
        result->as.declaration.type = parse_type(parser, false);
        value = result->as.declaration.type == TYPE_INFER ? NULL : typed_default(parser, false);
    } else {
        if (!expect(parser, TOK_DECLARE)) {
            return NULL;
        }
        value = expression(parser, 1);
    }
    if (parser->recover_syntax && (!value || parser->lexer.diag->code ||
        (parser->current.kind == TOK_RPAREN &&
         !line_break_between(parser->lexer.source, value->span.end, parser->current.span.start)))) {
        // Keep the binding, but never infer a value from a damaged initializer.
        result->as.declaration.incomplete = true;
        if (!value) value = node(parser, AST_NIL, parser->previous.span);
    }
    if (!value) return NULL;
    result->as.declaration.initializer = value;
    result->span.end = value->span.end;
    return result;
}

static Node *if_statement(Parser *parser, Token start)
{
    Node *first = NULL;
    Node **branch = &first;
    for (;;) {
        Node *current = node(parser, AST_IF, start.span);
        if (!current) {
            return NULL;
        }
        *branch = current;
        current->as.branch.condition = expression(parser, 1);
        if (!current->as.branch.condition || !expect(parser, TOK_THEN)) {
            return NULL;
        }
        current->as.branch.yes = block(parser);
        if (!match(parser, TOK_ELSE)) {
            break;
        }
        // Only a same-line "else if" shares this conditional's end.
        size_t after_else = parser->previous.span.end;
        if (parser->current.kind != TOK_IF ||
            memchr(parser->lexer.source->data + after_else, '\n',
                   parser->current.span.start - after_else)) {
            current->as.branch.no = block(parser);
            break;
        }
        start = advance(parser);
        branch = &current->as.branch.else_if;
    }
    if (!expect(parser, TOK_END)) {
        return NULL;
    }
    first->span.end = parser->previous.span.end;
    return first;
}

static Node *switch_statement(Parser *parser, Token start)
{
    Node *result = node(parser, AST_SWITCH, start.span);
    if (!result) {
        return NULL;
    }
    Node *selector = expression(parser, 1);
    if (!selector || !expect(parser, TOK_CASE)) {
        return NULL;
    }
    result->as.selection.selector = selector;
    SwitchCase **branch = &result->as.selection.cases;
    do {
        SwitchCase *arm = allocate(parser, sizeof *arm);
        if (!arm) {
            return NULL;
        }
        Node **value = &arm->values;
        do {
            *value = expression(parser, 1);
            if (!*value) {
                return NULL;
            }
            value = &(*value)->next;
        } while (match(parser, TOK_COMMA));
        if (!expect(parser, TOK_THEN)) {
            return NULL;
        }
        arm->body = block(parser);
        *branch = arm;
        branch = &arm->next;
    } while (match(parser, TOK_CASE));
    if (match(parser, TOK_ELSE)) {
        result->as.selection.otherwise = block(parser);
    }
    Span branches = {selector->span.end, parser->current.span.start};
    if (!expect(parser, TOK_END)) {
        return NULL;
    }
    if (parser->layout && !VECTOR_PUSH(&parser->layout->blocks, branches)) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, branches, "BL0001",
                       "cannot record switch block location");
        return NULL;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *loop_statement(Parser *parser, Token start)
{
    Node *result = node(parser, AST_FOR, start.span);
    if (!result) {
        return NULL;
    }
    if (parser->current.kind == TOK_NAME &&
        (parser->next.kind == TOK_IN || parser->next.kind == TOK_COMMA)) {
        Token var = advance(parser);
        if (match(parser, TOK_COMMA)) {
            result->as.loop.key = spelling(parser, var);
            result->as.loop.key_span = var.span;
            if (!expect(parser, TOK_NAME)) {
                return NULL;
            }
            var = parser->previous;
        }
        if (!expect(parser, TOK_IN)) {
            return NULL;
        }
        result->as.loop.variable = spelling(parser, var);
        result->as.loop.variable_span = var.span;
        result->as.loop.reverse = match(parser, TOK_REVERSE);
        result->as.loop.first = expression(parser, 1);
        if (match(parser, TOK_RANGE)) {
            result->as.loop.stop = expression(parser, 1);
        }
        if (match(parser, TOK_STEP)) {
            result->as.loop.step = expression(parser, 1);
        }
    } else if (parser->current.kind != TOK_THEN) {
        result->as.loop.first = expression(parser, 1);
    }
    if (parser->lexer.diag->code || !expect(parser, TOK_THEN)) {
        return NULL;
    }
    result->as.loop.body = block(parser);
    if (!expect(parser, TOK_END)) {
        return NULL;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *import_statement(Parser *parser, Token start)
{
    Node *result = node(parser, AST_IMPORT, start.span);
    if (!result) {
        return NULL;
    }
    if (match(parser, TOK_STRING)) {
        result->as.import.quoted = true;
        if (!string_decode(parser->lexer.source, parser->previous, parser->arena,
                           parser->lexer.diag, &result->as.import.path)) {
            return NULL;
        }
    } else if (match(parser, TOK_NAME)) {
        result->as.import.path = spelling(parser, parser->previous);
    } else {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, start.span, "BL1003",
                       "invalid import syntax: expected a module name or a quoted path");
        return NULL;
    }
    if (parser->current.kind == TOK_SLASH || parser->current.kind == TOK_DOT) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, start.span, "BL1003",
                       "invalid import syntax: enclose file paths in double quotes");
        return NULL;
    }
    Token target = parser->previous;
    result->as.import.path_span = target.span;
    if (match(parser, TOK_AS)) {
        if (!match(parser, TOK_NAME)) {
            Text path = spelling(parser, target);
            diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->previous.span, "BL1003",
                           "invalid import syntax for %.*s: expected an identifier after 'as'",
                           (int)path.length, path.data);
            return NULL;
        }
        result->as.import.alias = spelling(parser, parser->previous);
        result->as.import.alias_span = parser->previous.span;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *try_statement(Parser *parser, Token start)
{
    Node *result = node(parser, AST_TRY, start.span);
    if (!result) {
        return NULL;
    }
    result->as.attempt.body = block(parser);
    if (!expect(parser, TOK_CATCH) || !expect(parser, TOK_NAME)) {
        return NULL;
    }
    result->as.attempt.name = spelling(parser, parser->previous);
    result->as.attempt.name_span = parser->previous.span;
    result->as.attempt.handler = block(parser);
    if (!expect(parser, TOK_END)) {
        return NULL;
    }
    result->span.end = parser->previous.span.end;
    return result;
}

static Node *defer_statement(Parser *parser, Token start)
{
    bool body = match(parser, TOK_THEN);
    Node *result = node(parser, body ? AST_DEFER_BLOCK : AST_DEFER_CALL, start.span);
    if (!result) {
        return NULL;
    }
    if (body) {
        result->as.expression = block(parser);
        if (!expect(parser, TOK_END)) {
            return NULL;
        }
        result->span.end = parser->previous.span.end;
    } else {
        Node *call = expression(parser, 1);
        if (!call || call->kind != AST_CALL) {
            diagnostic_set(parser->lexer.diag, parser->lexer.source, start.span, "BL1003",
                           "defer requires a call or a then/end block");
            return NULL;
        }
        result->as.expression = call;
        result->span.end = call->span.end;
    }
    return result;
}

static bool assignment_operator(TokenKind kind)
{
    return kind == TOK_ASSIGN || (kind >= TOK_PLUS_SET && kind <= TOK_SHR_SET);
}

static bool named_token(Parser *parser, const char *name)
{
    return parser->current.kind == TOK_NAME &&
           text_equal(spelling(parser, parser->current), text_from_cstr(name));
}

static bool starts_region(Parser *parser)
{
    if (!named_token(parser, "region") ||
        line_break_between(parser->lexer.source, parser->current.span.end, parser->next.span.start)) {
        return false;
    }
    if (parser->next.kind == TOK_NAME) {
        Lexer lexer = parser->lexer;
        Diagnostic diagnostic = {0};
        lexer.diag = &diagnostic;
        return lexer_next(&lexer).kind == TOK_THEN;
    }
    return parser->next.kind == TOK_STRING || parser->next.kind == TOK_STRING_START ||
           parser->next.kind == TOK_THEN;
}

static bool ends_region(Parser *parser)
{
    switch (parser->next.kind) {
    case TOK_LPAREN: {
        if (!named_token(parser, "endregion")) return false;
        Parser probe = *parser;
        Diagnostic diagnostic = {0};
        probe.lexer.diag = &diagnostic;
        advance(&probe);
        return starts_receiver_modifier(&probe);
    }
    case TOK_LBRACKET: case TOK_DOT: case TOK_COLON: case TOK_DECLARE:
        return false;
    default:
        return named_token(parser, "endregion") && !assignment_operator(parser->next.kind);
    }
}

static bool starts_return_value(Parser *parser, bool region_body)
{
    switch (parser->current.kind) {
    case TOK_NAME:
        return parser->next.kind != TOK_DECLARE && parser->next.kind != TOK_COLON &&
            !assignment_operator(parser->next.kind) && !starts_region(parser) &&
            !(region_body && !binding_power(parser->next.kind) && parser->next.kind != TOK_LBRACE &&
              line_break_between(parser->lexer.source, parser->previous.span.end, parser->current.span.start) &&
              ends_region(parser));
    case TOK_FN:
        return parser->next.kind == TOK_LPAREN;
    case TOK_LPAREN:
        return !starts_receiver_modifier(parser);
    case TOK_INTEGER: case TOK_DECIMAL: case TOK_STRING: case TOK_STRING_START: case TOK_COLOR_LITERAL:
    case TOK_TRUE: case TOK_FALSE:
    case TOK_NIL: case TOK_LBRACKET: case TOK_LBRACE:
    case TOK_AWAIT: case TOK_PLUS: case TOK_MINUS: case TOK_NOT: case TOK_BIT_NOT:
        return true;
    default:
        return false;
    }
}

static bool skip_parameter_list(Parser *parser)
{
    if (!match(parser, TOK_LPAREN)) return false;
    unsigned depth = 1;
    while (depth && parser->current.kind != TOK_EOF && parser->current.kind != TOK_ERROR) {
        TokenKind kind = advance(parser).kind;
        if (kind == TOK_LPAREN) ++depth;
        if (kind == TOK_RPAREN) --depth;
    }
    return depth == 0;
}

static bool starts_legacy_receiver(Parser *parser)
{
    Parser probe = *parser;
    Diagnostic diagnostic = {0};
    probe.lexer.diag = &diagnostic;
    advance(&probe);
    // Recognize the old order only to report a migration diagnostic.
    return skip_parameter_list(&probe) && match(&probe, TOK_NAME) &&
           skip_parameter_list(&probe) && probe.current.kind == TOK_ARROW;
}

static Node *statement(Parser *parser, bool region_body)
{
    Token start = parser->current;
    bool exported = match(parser, TOK_EXPORT);
    TokenKind kind = parser->current.kind;
    if (match(parser, TOK_CONST)) {
        return declaration(parser, start, true, exported);
    }
    if (match(parser, TOK_SIGNAL)) {
        return signal_declaration(parser, start, exported);
    }
    if (kind == TOK_NAME && (parser->next.kind == TOK_DECLARE || parser->next.kind == TOK_COLON)) {
        return declaration(parser, start, false, exported);
    }
    if (kind == TOK_FN && parser->next.kind == TOK_NAME) {
        advance(parser);
        return function(parser, start, true, exported, false);
    }
    if (kind == TOK_LPAREN && (exported || starts_receiver_modifier(parser))) {
        return function(parser, start, true, exported, true);
    }
    if (kind == TOK_FN && parser->next.kind == TOK_LPAREN && starts_legacy_receiver(parser)) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span, "BL1003",
                       "put the receiver before 'fn': (receiver : Type) fn name(...)");
        return NULL;
    }
    if (exported) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, start.span, "BL1003",
                       "'export' must precede a declaration");
        return NULL;
    }
    switch (kind) {
    case TOK_IF: advance(parser); return if_statement(parser, start);
    case TOK_SWITCH: advance(parser); return switch_statement(parser, start);
    case TOK_FOR: advance(parser); return loop_statement(parser, start);
    case TOK_TRY: advance(parser); return try_statement(parser, start);
    case TOK_DEFER: advance(parser); return defer_statement(parser, start);
    case TOK_IMPORT: advance(parser); return import_statement(parser, start);
    case TOK_BREAK: case TOK_CONTINUE:
        advance(parser);
        return node(parser, kind == TOK_BREAK ? AST_BREAK : AST_CONTINUE, start.span);
    case TOK_RETURN: case TOK_THROW: {
        advance(parser);
        Node *result = node(parser, kind == TOK_THROW ? AST_THROW : AST_RETURN, start.span);
        if (result && (kind == TOK_THROW || starts_return_value(parser, region_body))) {
            result->as.expression = expression(parser, 1);
            if (!result->as.expression) {
                return NULL;
            }
            result->span.end = result->as.expression->span.end;
        }
        return result;
    }
    default:
        break;
    }
    Node *left = expression(parser, 1);
    if (!left) {
        return NULL;
    }
    if (assignment_operator(parser->current.kind)) {
        Token op = advance(parser);
        Node *value = expression(parser, 1);
        if (!value) {
            return NULL;
        }
        Node *result = node(parser, AST_ASSIGN, (Span){left->span.start, value->span.end});
        if (result) {
            result->as.assignment.target = left;
            result->as.assignment.op = op.kind;
            result->as.assignment.op_span = op.span;
            result->as.assignment.value = value;
        }
        return result;
    }
    if (left->kind != AST_CALL && left->kind != AST_AWAIT) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, left->span, "BL1003",
                       "expected a declaration, assignment or function call");
        return NULL;
    }
    Node *result = node(parser, AST_EXPRESSION, left->span);
    if (result) {
        result->as.expression = left;
    }
    return result;
}

static void record_block(Parser *parser, Span body)
{
    if (parser->layout && !parser->lexer.diag->code && !VECTOR_PUSH(&parser->layout->blocks, body)) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, body, "BL0001",
                       "cannot record block location");
    }
}

static Node **statements(Parser *parser, Node **tail, Span region);

static Node **region_statements(Parser *parser, Node **tail)
{
    Token opening = advance(parser);
    if (parser->region_depth == MAX_SYNTAX_DEPTH) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, opening.span, "BL1003",
                       "region nesting exceeds %d", MAX_SYNTAX_DEPTH);
        return tail;
    }
    if (!match(parser, TOK_STRING)) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span, "BL1003",
                       "expected a quoted region name after 'region'");
        return tail;
    }
    Text name;
    if (!string_decode(parser->lexer.source, parser->previous, parser->arena, parser->lexer.diag, &name) ||
        !expect(parser, TOK_THEN)) {
        return tail;
    }
    size_t start = parser->previous.span.end;
    ++parser->region_depth;
    tail = statements(parser, tail, opening.span);
    --parser->region_depth;
    record_block(parser, (Span){start, parser->current.span.start});
    if (ends_region(parser)) advance(parser);
    return tail;
}

static Node **statements(Parser *parser, Node **tail, Span region)
{
    Diagnostic *diag = parser->lexer.diag;
    while (parser->current.kind != TOK_EOF) {
        if (diag->code && (!parser->recover_syntax || !strcmp(diag->code, "BL0001"))) break;
        if (block_boundary(parser->current.kind)) {
            if (!parser->recover_syntax || parser->block_depth > 1 || region.end) break;
            advance(parser);
            continue;
        }
        size_t start = parser->current.span.start;
        Node *result = NULL;
        if (starts_region(parser)) {
            tail = region_statements(parser, tail);
        } else if (ends_region(parser)) {
            if (region.end) return tail;
            if (parser->region_depth) break;
            if (!parser->recover_syntax) {
                diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span, "BL1003",
                               "'endregion' has no matching 'region'");
                break;
            }
            advance(parser);
        } else {
            result = statement(parser, region.end != 0);
            if (result) {
                *tail = result;
                tail = &result->next;
            } else if (!diag->code) break;
        }
        if (!diag->code) continue;
        if (!parser->recover_syntax || !strcmp(diag->code, "BL0001")) break;
        // Synchronize once through the token stream. Keep the original offsets,
        // nested block boundaries and any later declarations on the same line.
        while (parser->current.kind != TOK_EOF && !block_boundary(parser->current.kind)) {
            Token token = parser->current;
            if (token.span.start > start &&
                (line_break_between(parser->lexer.source, parser->previous.span.end, token.span.start) ||
                 (token.kind == TOK_NAME && (parser->next.kind == TOK_DECLARE || parser->next.kind == TOK_COLON)))) break;
            if (token.kind == TOK_ERROR && token.span.start == token.span.end) return tail;
            advance(parser);
        }
        if (result && result->kind == AST_DECLARATION && result->as.declaration.incomplete) {
            result->span.end = parser->previous.span.end;
        }
        *diag = (Diagnostic){0};
    }
    if (region.end && !parser->recover_syntax) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, region, "BL1003",
                       "region is missing 'endregion' before '%s'", token_name(parser->current.kind));
    }
    return tail;
}

static Node *block(Parser *parser)
{
    if (parser->block_depth == MAX_SYNTAX_DEPTH) {
        diagnostic_set(parser->lexer.diag, parser->lexer.source, parser->current.span, "BL1003",
                       "block nesting exceeds %d", MAX_SYNTAX_DEPTH);
        return NULL;
    }
    size_t start = parser->previous.span.end;
    ++parser->block_depth;
    Node *first = NULL;
    statements(parser, &first, (Span){0});
    --parser->block_depth;
    if (parser->block_depth) record_block(parser, (Span){start, parser->current.span.start});
    return first;
}

bool parse_source_options(const Source *source, Arena *arena, Types *types, Diagnostic *diag,
                          Node **statements, SourceParseOptions options)
{
    if (!source_validate_utf8(source, diag)) {
        return false;
    }
    Parser parser = {.lexer = {.source = source, .diag = diag}, .arena = arena, .types = types,
                     .layout = options.layout, .builtin_types = options.builtin_types,
                     .recover_syntax = options.recover_syntax};
    parser.current = lexer_next(&parser.lexer);
    parser.next = lexer_next(&parser.lexer);
    *statements = block(&parser);
    return expect(&parser, TOK_EOF) && !diag->code;
}

bool parse_source(const Source *source, Arena *arena, Types *types, Diagnostic *diag, Node **statements)
{
    return parse_source_options(source, arena, types, diag, statements, (SourceParseOptions){0});
}
