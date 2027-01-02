#include "debug_expression.h"
#include "game_value.h"

#include <stdlib.h>
#include <string.h>

static bool inspectable(const Node *node)
{
    switch (node->kind) {
    case AST_INTEGER: case AST_DECIMAL: case AST_STRING: case AST_BOOL: case AST_NIL:
    case AST_COLOR: case AST_NAME:
        return true;
    case AST_UNARY:
        return inspectable(node->as.unary.operand);
    case AST_BINARY:
        return inspectable(node->as.binary.left) && inspectable(node->as.binary.right);
    case AST_MEMBER:
        return inspectable(node->as.member.object);
    case AST_INDEX:
        return inspectable(node->as.index.object) && inspectable(node->as.index.index);
    default:
        return false;
    }
}

bool debug_expression_parse(Text text, DebugExpression *result, char message[512])
{
    static const char prefix[] = "value := ";
    if (!text.length || text.length > 4096) {
        snprintf(message, 512, "enter an expression of at most 4096 bytes");
        return false;
    }
    result->text = malloc(sizeof prefix + text.length);
    if (!result->text) {
        snprintf(message, 512, "cannot allocate expression");
        return false;
    }
    memcpy(result->text, prefix, sizeof prefix - 1);
    memcpy(result->text + sizeof prefix - 1, text.data, text.length);
    size_t length = sizeof prefix - 1 + text.length;
    result->text[length] = '\0';
    Source source = {.path = "<debug expression>", .data = result->text, .length = length};
    Types types = {0};
    Diagnostic diag = {0};
    Node *statement = NULL;
    bool ok = parse_source(&source, &result->arena, &types, &diag, &statement);
    types_destroy(&types);
    if (ok && statement && !statement->next && statement->kind == AST_DECLARATION &&
        inspectable(statement->as.declaration.initializer)) {
        result->expression = statement->as.declaration.initializer;
        return true;
    }
    snprintf(message, 512, "%s", diag.code ? diag.message :
             "use a read-only expression of literals, variables, operators or collection members");
    debug_expression_destroy(result);
    return false;
}

void debug_expression_destroy(DebugExpression *expression)
{
    arena_destroy(&expression->arena);
    free(expression->text);
    *expression = (DebugExpression){0};
}

static const char *access_collection(Heap *heap, Value collection, Value key, Value *result)
{
    HeapStatus status;
    if (collection.kind == VALUE_DICT) {
        status = heap_dict_get(heap, collection, key, result);
    } else if (collection.kind == VALUE_ARRAY) {
        int64_t index;
        if (!value_as_integer(key, &index) || index < 0 || (uint64_t)index > SIZE_MAX) {
            return "expected a nonnegative array index";
        }
        status = heap_array_get(heap, collection, (size_t)index, result);
    } else {
        return "expression indexing expects an array or dictionary";
    }
    return status == HEAP_OK ? NULL : heap_status_message(status);
}

static const char *evaluate(const Node *node, Vm *vm, uint64_t frame, Value *result)
{
    switch (node->kind) {
    case AST_NAME: {
        DebugVariable variable;
        if (!vm_debug_find(vm, frame, node->as.text, &variable) || variable.value.kind == VALUE_VOID) {
            return "variable is not available in this frame";
        }
        *result = variable.value;
        value_retain(*result);
        return NULL;
    }
    case AST_INTEGER: {
        uint64_t integer;
        if (!integer_magnitude(node->as.text, INT64_MAX, &integer)) {
            return "integer is outside signed 64-bit range";
        }
        *result = value_integer((int64_t)integer);
        return NULL;
    }
    case AST_DECIMAL: {
        char input[4097];
        memcpy(input, node->as.text.data, node->as.text.length);
        input[node->as.text.length] = '\0';
        return value_decimal(input, result) ? NULL : "number is outside binary64 range";
    }
    case AST_STRING:
        *result = value_string(node->as.text);
        return NULL;
    case AST_COLOR:
        *result = color_literal(node->as.text);
        return NULL;
    case AST_NIL:
        *result = (Value){.kind = VALUE_NIL};
        return NULL;
    case AST_BOOL:
        *result = value_bool(node->as.boolean);
        return NULL;
    case AST_UNARY: {
        if (node->as.unary.op == TOK_MINUS && node->as.unary.operand->kind == AST_INTEGER) {
            uint64_t integer;
            if (integer_magnitude(node->as.unary.operand->as.text, UINT64_C(1) << 63, &integer) &&
                integer == (UINT64_C(1) << 63)) {
                *result = value_integer(INT64_MIN);
                return NULL;
            }
        }
        Value operand;
        const char *error = evaluate(node->as.unary.operand, vm, frame, &operand);
        if (error) return error;
        error = value_unary(node->as.unary.op, operand, result);
        value_release(operand);
        return error;
    }
    case AST_BINARY: {
        Value left, right;
        TokenKind op = node->as.binary.op;
        const char *error = evaluate(node->as.binary.left, vm, frame, &left);
        if (error) {
            return error;
        }
        bool logical = op == TOK_AND || op == TOK_OR;
        if (logical && left.kind != VALUE_BOOL) {
            value_release(left);
            return "a boolean operator requires bool operands";
        }
        if (logical && left.as.boolean == (op == TOK_OR)) {
            *result = left;
            return NULL;
        }
        error = evaluate(node->as.binary.right, vm, frame, &right);
        if (!error) {
            error = value_binary(op, left, right, result);
            value_release(right);
        }
        value_release(left);
        return error;
    }
    case AST_MEMBER: case AST_INDEX: {
        bool member = node->kind == AST_MEMBER;
        const Node *object = member ? node->as.member.object : node->as.index.object;
        Value collection;
        const char *error = evaluate(object, vm, frame, &collection);
        if (error) {
            return error;
        }
        Value key;
        if (member) {
            key = value_string(node->as.member.name);
        } else {
            error = evaluate(node->as.index.index, vm, frame, &key);
            if (error) {
                value_release(collection);
                return error;
            }
        }
        error = game_value_type(value_type(collection)) && value_type(key) == TYPE_STRING ?
            game_member(collection, value_string_text(key), result) :
            access_collection(vm_debug_heap(vm), collection, key, result);
        if (!error) value_retain(*result);
        value_release(key);
        value_release(collection);
        return error;
    }
    default: return "expression is unavailable";
    }
}

const char *debug_expression_eval(const DebugExpression *expression, Vm *vm, uint64_t frame, Value *result)
{
    return evaluate(expression->expression, vm, frame, result);
}
