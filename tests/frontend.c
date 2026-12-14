#include "ast.h"

#include <stdlib.h>
#include <string.h>

#define REQUIRE(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        diagnostic_print(stderr, &diag); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static void parse_valid(void)
{
    const char *script =
        "import \"./settings\" as cfg\r\n"
        "export const title := \"Blit \\{\\} \"\n"
        "fn f(left : number, right) -> number return left + right * 2 end\n"
        "for i in reverse 2..10 step 2 then\n"
        "  if i > 5 and not false then print(f(right = i, left = 1))\n"
        "  else if i == 2 then break else continue end end // comment\n";
    Source source = {.path = "frontend.bl", .data = script, .length = strlen(script)};
    Arena arena = {0};
    Types types = {0};
    Diagnostic diag = {0};
    Node *ast = NULL;
    REQUIRE(parse_source(&source, &arena, &types, &diag, &ast));
    REQUIRE(ast && ast->kind == AST_IMPORT);
    REQUIRE(text_equal(ast->as.import.alias, text_from_cstr("cfg")));
    Node *title = ast->next;
    REQUIRE(title->kind == AST_DECLARATION && title->as.declaration.exported);
    REQUIRE(text_equal(title->as.declaration.initializer->as.text, text_from_cstr("Blit {} ")));
    Node *fn = title->next;
    REQUIRE(fn->kind == AST_FN);
    REQUIRE(fn->as.function.parameters->type == TYPE_NUMBER);
    REQUIRE(fn->as.function.parameters->next->type == TYPE_ANY);
    Node *sum = fn->as.function.body->as.expression;
    REQUIRE(sum->as.binary.op == TOK_PLUS);
    REQUIRE(sum->as.binary.right->as.binary.op == TOK_STAR);
    Node *loop = fn->next;
    REQUIRE(loop->kind == AST_FOR && loop->as.loop.reverse && loop->as.loop.step);
    REQUIRE(loop->as.loop.stop->kind == AST_INTEGER);
    Node *branch = loop->as.loop.body;
    REQUIRE(branch->as.branch.condition->as.binary.op == TOK_AND);
    REQUIRE(branch->as.branch.no->kind == AST_IF);
    Node *inner_call = branch->as.branch.yes->as.expression->as.call.arguments->value;
    REQUIRE(text_equal(inner_call->as.call.arguments->name, text_from_cstr("right")));
    REQUIRE(text_equal(inner_call->as.call.arguments->next->name, text_from_cstr("left")));
    REQUIRE(loop->next == NULL);
    arena_destroy(&arena);
    types_destroy(&types);
}

static void parse_invalid(const char *script, const char *code, size_t line, size_t column)
{
    Source source = {.path = "invalid.bl", .data = script, .length = strlen(script)};
    Arena arena = {0};
    Types types = {0};
    Diagnostic diag = {0};
    Node *ast = NULL;
    REQUIRE(!parse_source(&source, &arena, &types, &diag, &ast));
    REQUIRE(diag.code && strcmp(diag.code, code) == 0);
    size_t actual_line, actual_column;
    source_location(&source, diag.span.start, &actual_line, &actual_column);
    REQUIRE(actual_line == line && actual_column == column);
    arena_destroy(&arena);
    types_destroy(&types);
}

int main(void)
{
    parse_valid();
    parse_invalid("x := 2\nif true print(x) end", "BL1003", 2, 9);
    parse_invalid("print(named = 1, 2)", "BL1003", 1, 18);
    parse_invalid("title := \"é\"\nvalue : then = 1", "BL2001", 2, 9);
    parse_invalid("print(\"é\") @", "BL1002", 1, 12);
    parse_invalid("print(\"\xc0\x80\")", "BL1001", 1, 8);
    parse_invalid("print('x')", "BL1002", 1, 7);
    parse_invalid("a := 2e+", "BL1002", 1, 6);
    return 0;
}
