#include "program.h"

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
        "  else if i == 2 then break else continue end end // comment\n"
        "if true then else\r\n"
        "    if false then end\r\n"
        "end\n";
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
    REQUIRE(!branch->as.branch.no && branch->as.branch.else_if && branch->as.branch.else_if->kind == AST_IF);
    Node *inner_call = branch->as.branch.yes->as.expression->as.call.arguments->value;
    REQUIRE(text_equal(inner_call->as.call.arguments->name, text_from_cstr("right")));
    REQUIRE(text_equal(inner_call->as.call.arguments->next->name, text_from_cstr("left")));
    Node *outer = loop->next;
    REQUIRE(outer && outer->kind == AST_IF && !outer->next && !outer->as.branch.else_if);
    Node *inner = outer->as.branch.no;
    REQUIRE(inner && inner->kind == AST_IF && !inner->next && !inner->as.branch.yes && !inner->as.branch.no);
    REQUIRE(inner->span.end == strlen(script) - strlen("\r\nend\n"));
    REQUIRE(outer->span.end == strlen(script) - 1);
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

static bool dictionary_source(void *context, const char *path, Text *source)
{
    (void)path;
    *source = text_from_cstr(context);
    return true;
}

// Exercise both dictionary positions for every built-in value type, including
// future additions, without requiring hardware to create each resource.
static void dictionary_types(const char *path)
{
    for (Type type = TYPE_ANY; type < TYPE_BUILTIN_COUNT; ++type) {
        if (type == TYPE_VOID || !types_known(NULL, type)) continue;
        Diagnostic diag = {0};
        const char *name = type_name(type);
        char script[256];
        int length = snprintf(script, sizeof script,
            "table : dict[%s, %s] = {}\nother := dict[%s, %s] {}\n"
            "free(table)\nfree(other)\n", name, name, name, name);
        REQUIRE(length > 0 && (size_t)length < sizeof script);
        Program program = {.overlay = {dictionary_source, script}};
        REQUIRE(program_load(&program, path, NULL, &diag));
        REQUIRE(program_compile(&program, &diag));
        program_destroy(&program);
    }
}

static void switch_lowering(const char *path)
{
    Program program = {0};
    Diagnostic diag = {0};
    REQUIRE(program_load(&program, path, NULL, &diag));
    REQUIRE(program_compile(&program, &diag));
    const char *const names[] = {"classify", "action"};
    const uint32_t widths[] = {6, 4};
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        const Symbol *symbol = module_symbol(program.entry, text_from_cstr(names[i]));
        REQUIRE(symbol && symbol->function != NO_INDEX);
        const Function *fn = program.functions.data[symbol->function];
        bool found = false;
        for (size_t j = 0; j < fn->instructions.count; ++j) {
            const Instruction *ins = &fn->instructions.data[j];
            found |= ins->op == OP_SWITCH && ins->c == widths[i];
        }
        REQUIRE(found);
    }
    program_destroy(&program);
}

int main(int argc, char **argv)
{
    parse_valid();
    parse_invalid("x := 2\nif true print(x) end", "BL1003", 2, 9);
    parse_invalid("print(named = 1, 2)", "BL1003", 1, 18);
    parse_invalid("title := \"é\"\nvalue : then = 1", "BL2001", 2, 9);
    parse_invalid("print(\"é\") @", "BL1002", 1, 12);
    parse_invalid("print(\"\xc0\x80\")", "BL1001", 1, 8);
    parse_invalid("print('x')", "BL1002", 1, 7);
    parse_invalid("a := 2e+", "BL1002", 1, 6);
    parse_invalid("endregion", "BL1003", 1, 1);
    parse_invalid("region name then\nendregion", "BL1003", 1, 8);
    parse_invalid("region \"{name}\" then\nendregion", "BL1003", 1, 8);
    parse_invalid("region \"name\"\nendregion", "BL1003", 2, 1);
    parse_invalid("region \"name\" then\nprint(42)\n", "BL1003", 1, 1);
    parse_invalid("fn show()\nregion \"inner\" then\nend", "BL1003", 2, 1);
    if (argc > 1) {
        dictionary_types(argv[1]);
        switch_lowering(argv[1]);
    }
    return 0;
}
