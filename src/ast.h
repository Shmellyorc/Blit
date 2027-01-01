#ifndef BLIT_AST_H
#define BLIT_AST_H

#include "lexer.h"
#include "types.h"

typedef enum {
    AST_INTEGER, AST_DECIMAL, AST_STRING, AST_INTERPOLATION, AST_BOOL, AST_NIL, AST_NAME, AST_COLOR, AST_DEFAULT,
    AST_ARRAY, AST_DICT, AST_ENUM_DEFINITION, AST_RECORD_DEFINITION, AST_AWAIT, AST_SIGNAL,
    AST_UNARY, AST_BINARY, AST_MEMBER, AST_INDEX, AST_CALL, AST_FN,
    AST_DECLARATION, AST_ASSIGN, AST_EXPRESSION, AST_IF, AST_SWITCH, AST_FOR,
    AST_BREAK, AST_CONTINUE, AST_RETURN, AST_IMPORT, AST_TRY, AST_THROW,
    AST_DEFER_CALL, AST_DEFER_BLOCK,
} NodeKind;

typedef struct Node Node;

typedef struct SwitchCase {
    Node *values;
    Node *body;
    struct SwitchCase *next;
} SwitchCase;

typedef struct Parameter {
    Text name;
    Type type;
    Span span;
    Node *default_value;
    struct Parameter *next;
} Parameter;

typedef struct Argument {
    Text name;
    Span name_span;
    Node *value;
    struct Argument *next;
} Argument;

typedef struct Field {
    Text name;
    Span span;
    Type type;
    union {
        Node *key;
        const struct Symbol *included;
    };
    Node *value; // NULL for a named dictionary inclusion; type is its target.
    struct Field *next;
} Field;

typedef struct EnumSyntax {
    Text name;
    Text digits;
    Span span;
    bool negative;
    struct EnumSyntax *next;
} EnumSyntax;

struct Node {
    NodeKind kind;
    Span span;
    unsigned height;
    Node *next;
    union {
        Text text;
        bool boolean;
        struct { TokenKind op; Span op_span; Node *operand; } unary;
        struct { TokenKind op; Span op_span; Node *left; Node *right; } binary;
        struct { Node *object; Text name; Span name_span; } member;
        struct { Node *object; Node *index; } index;
        struct { Field *fields; Type type; } dictionary;
        EnumSyntax *members;
        struct { Text name; Parameter *parameters; } signal;
        struct { Node *callee; Argument *arguments; bool record; } call;
        struct {
            Text name;
            Span name_span;
            Text owner;
            Span owner_span;
            Parameter *parameters;
            Type result;
            bool receiver;
            bool implicit_result;
            Node *body;
            bool exported;
        } function;
        struct {
            Text name;
            Span name_span;
            Type type;
            Node *initializer;
            bool constant;
            bool incomplete;
            bool exported;
        } declaration;
        struct { Node *target; TokenKind op; Span op_span; Node *value; } assignment;
        Node *expression;
        struct { Node *condition; Node *yes; Node *no; Node *else_if; } branch;
        struct { Node *selector; SwitchCase *cases; Node *otherwise; } selection;
        struct { Node *body; Node *handler; Text name; Span name_span; } attempt;
        struct {
            Text variable;
            Span variable_span;
            Text key;
            Span key_span;
            Node *first;
            Node *stop;
            Node *step;
            Node *body;
            bool reverse;
        } loop;
        struct { Text path; Text alias; Span path_span; Span alias_span; bool quoted; } import;
    } as;
};

typedef struct {
    Span *data;
    size_t count;
    size_t capacity;
} SyntaxSpans;

typedef struct {
    SyntaxSpans blocks;
    SyntaxSpans prefix_operators;
    SyntaxSpans receiver_modifiers;
} SourceLayout;

typedef struct {
    Span span;
    Type type;
} BuiltinTypeUse;

typedef struct {
    BuiltinTypeUse *data;
    size_t count;
    size_t capacity;
} BuiltinTypeUses;

typedef struct {
    SourceLayout *layout;
    BuiltinTypeUses *builtin_types;
    bool recover_syntax;
} SourceParseOptions;

bool parse_source(const Source *source, Arena *arena, Types *types, Diagnostic *diag, Node **statements);
bool parse_source_options(const Source *source, Arena *arena, Types *types, Diagnostic *diag,
                          Node **statements, SourceParseOptions options);

#endif
