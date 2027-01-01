#include "program.h"
#include "archive.h"
#include "paths.h"

#include <stdlib.h>
#include <string.h>

Symbol *module_symbol(const Module *module, Text name)
{
    for (Symbol *symbol = module->symbols; symbol; symbol = symbol->next) {
        if (text_equal(symbol->name, name)) {
            return symbol;
        }
    }
    return NULL;
}

const Import *module_import(const Module *module, Text alias)
{
    for (const Import *import = module->imports; import; import = import->next) {
        if (text_equal(import->alias, alias)) {
            return import;
        }
    }
    return NULL;
}

const RecordFactory *record_factory(const RecordDefinition *record, Text name)
{
    for (const RecordFactory *factory = record->factories; factory; factory = factory->next) {
        if (text_equal(factory->name, name)) {
            return factory;
        }
    }
    return NULL;
}

void program_commit_extension(Program *program, Program *stage)
{
    if (program->root) {
        arena_absorb(&stage->arena, &program->arena);
        arena_absorb(&stage->types.arena, &program->types.arena);
        Module *borrowed_modules = program->borrowed_modules;
        size_t borrowed_functions = program->borrowed_functions;
        program->borrowed_modules = program->modules;
        program->borrowed_functions = program->functions.count;
        if (program->root == stage->root) {
            stage->borrowed_root = program->borrowed_root;
            program->borrowed_root = true;
        }
        program_destroy(program);
        stage->borrowed_modules = borrowed_modules;
        stage->borrowed_functions = borrowed_functions;
    }
    *program = *stage;
    *stage = (Program){0};
}

void program_destroy(Program *program)
{
    for (size_t i = program->borrowed_functions; program->functions.data && i < program->functions.count; ++i) {
        Function *function = program->functions.data[i];
        if (!function) {
            continue;
        }
        free(function->instructions.data);
        free(function->spans.data);
        free(function->calls.data);
        free(function->ranges.data);
        free(function->arrays.data);
        free(function->dictionaries.data);
        free(function->iterations.data);
        free(function->captures.data);
        free(function->debug_locals.data);
        free(function->signals.data);
        free(function->writes.data);
    }
    for (Module *module = program->modules; module != program->borrowed_modules; module = module->next) {
        free((char *)module->source.path);
        free((char *)module->source.data);
    }
    if (!program->borrowed_root) {
        free((char *)program->root);
    }
    types_destroy(&program->types);
    free(program->order.data);
    free(program->functions.data);
    free(program->globals.data);
    free(program->constants.data);
    free(program->warnings.data);
    free(program->import_errors.data);
    free(program->references.data);
    arena_destroy(&program->arena);
    *program = (Program){0};
}

static bool lifecycle_void_function(const Function *fn)
{
    if (!fn->implicit_result) return fn->result == TYPE_VOID;
    for (size_t i = 0; i < fn->instructions.count; ++i) {
        Instruction ins = fn->instructions.data[i];
        if (ins.op == OP_RETURN && ins.a != NO_INDEX) return false;
    }
    return true;
}

bool program_prepare_lifecycles(Program *program, Diagnostic *diag)
{
    for (size_t i = program->borrowed_functions; i < program->functions.count; ++i) {
        Function *fn = program->functions.data[i];
        Type type = type_base(fn->result);
        if (type != TYPE_DICT && type != TYPE_ARRAY && type != TYPE_ANY) continue;
        for (size_t j = 0; j < fn->instructions.count; ++j) {
            Instruction ins = fn->instructions.data[j];
            if (ins.op == OP_RETURN && ins.a != NO_INDEX && ins.b != RETURN_NON_COLLECTION) {
                fn->constructs_result = true;
                break;
            }
        }
    }
    for (size_t i = program->borrowed_types; i < program->types.count; ++i) {
        RecordShape *shape = program->types.data[i].shape;
        if (!shape || !shape->method_count) continue;
        const char *const names[] = {"enter", "exit"};
        uint32_t *callbacks[] = {&shape->enter_callback, &shape->exit_callback};
        for (size_t j = 0; j < 2; ++j) {
            const RecordMethod *method = record_method(shape, text_from_cstr(names[j]));
            if (!method) continue;
            const Function *fn = program->functions.data[method->function];
            if (fn->parameter_count != 1 || !lifecycle_void_function(fn)) continue;
            if (fn->may_await) {
                diagnostic_set(diag, &fn->module->source, fn->span, "BL2002",
                               "receiver lifecycle callback %s must run without awaiting", names[j]);
                return false;
            }
            *callbacks[j] = fn->index + 1;
        }
    }
    for (size_t i = program->borrowed_order; i < program->order.count; ++i) {
        Module *module = program->order.data[i];
        const char *const names[] = {"enter", "exit"};
        uint32_t *callbacks[] = {&module->shared_enter, &module->shared_exit};
        for (size_t j = 0; j < 2; ++j) {
            const Symbol *symbol = module_symbol(module, text_from_cstr(names[j]));
            if (!symbol || symbol->function == NO_INDEX) continue;
            Function *fn = program->functions.data[symbol->function];
            if (fn->parameter_count || !lifecycle_void_function(fn)) continue;
            *callbacks[j] = fn->index + 1;
            fn->shared_lifecycle = j == 0 ? SHARED_ENTER : SHARED_EXIT;
        }
    }
    return true;
}

static bool program_callbacks(const Program *program, Module *module, const Symbol **callbacks,
                              bool scene, Diagnostic *diag)
{
    static const char *const names[SCENE_CALLBACK_COUNT] = {
        "enter", "fixed_update", "update", "draw", "exit", "pause", "resume",
    };
    if (!module) {
        return true;
    }
    size_t count = scene ? (size_t)SCENE_CALLBACK_COUNT : (size_t)LIFECYCLE_COUNT;
    for (size_t role = 0; role < count; ++role) {
        const Symbol *symbol = module_symbol(module, text_from_cstr(names[role]));
        if (!symbol || symbol->function == NO_INDEX) {
            continue;
        }
        const Function *fn = program->functions.data[symbol->function];
        bool delta = role == LIFECYCLE_FIXED_UPDATE || role == LIFECYCLE_UPDATE;
        if (scene && role == LIFECYCLE_ENTER) {
            if (fn->parameter_count > 1) {
                diagnostic_set(diag, &module->source, symbol->span, "BL2002",
                               "scene callback enter must take zero or one argument");
                return false;
            }
        } else if (fn->parameter_count != (uint32_t)delta) {
            diagnostic_set(diag, &module->source, symbol->span, "BL2002",
                           "%s callback %s must take %u argument(s)", scene ? "scene" : "entry",
                           names[role], (unsigned)delta);
            return false;
        }
        if (delta && fn->parameters[0].type != TYPE_ANY && fn->parameters[0].type != TYPE_FLOAT &&
            fn->parameters[0].type != TYPE_NUMBER) {
            diagnostic_set(diag, &module->source, fn->parameters[0].span, "BL2002",
                           "%s callback %s needs a parameter that accepts float seconds", scene ? "scene" : "entry",
                           names[role]);
            return false;
        }
        bool can_await = !scene && role == LIFECYCLE_ENTER;
        if ((!fn->implicit_result && fn->result != TYPE_VOID) || (!can_await && fn->may_await)) {
            diagnostic_set(diag, &module->source, symbol->span, "BL2002",
                           "%s callback %s must %s", scene ? "scene" : "entry", names[role],
                           can_await ? "return void" : "return void and run without awaiting");
            return false;
        }
        callbacks[role] = symbol;
    }
    return true;
}

bool program_entry_callbacks(Program *program, bool xpack, Diagnostic *diag)
{
    // A pack can select a data-bearing scene as its first or only script.
    // Keep the existing entry checks for previously supported pack images.
    if (xpack && program->entry) {
        const Symbol *enter = module_symbol(program->entry, text_from_cstr("enter"));
        if (enter && enter->function != NO_INDEX && program->functions.data[enter->function]->parameter_count) {
            const Symbol *callbacks[SCENE_CALLBACK_COUNT] = {0};
            return program_scene_callbacks(program, program->entry, callbacks, diag);
        }
    }
    return program_callbacks(program, program->entry, program->lifecycle, false, diag);
}

bool program_scene_callbacks(const Program *program, Module *module,
                             const Symbol *callbacks[SCENE_CALLBACK_COUNT], Diagnostic *diag)
{
    return program_callbacks(program, module, callbacks, true, diag);
}

Module *program_compiled_scene(const Program *program, Text path, Diagnostic *diag)
{
    char *relative = NULL;
    const char *error = path_normalize(path, &relative);
    if (error || !archive_path_valid(text_from_cstr(relative))) {
        free(relative);
        diagnostic_set(diag, NULL, (Span){0}, "BL3001", "scene path must stay within the game bundle");
        return NULL;
    }
    char *name = NULL;
    error = path_project(program->root, text_from_cstr(relative), &name);
    free(relative);
    if (error) {
        diagnostic_set(diag, NULL, (Span){0}, "BL3001", "%s", error);
        return NULL;
    }
    for (Module *module = program->modules; module; module = module->next) {
        if (!module->pack && strcmp(module->source.path, name) == 0) {
            free(name);
            return module;
        }
    }
    diagnostic_set(diag, NULL, (Span){0}, "BL3001", "scene '%.*s' is absent from the compiled game bundle",
                   (int)path.length, path.data);
    free(name);
    return NULL;
}
