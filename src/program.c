#include "program.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_IMPORT_DEPTH = 128 };

static bool out_of_memory(Diagnostic *diag, const Source *source, Span span)
{
    diagnostic_set(diag, source, span, "BL0001", "out of memory");
    return false;
}

bool program_reference(Program *program, Diagnostic *diag, SemanticReference reference)
{
    bool record = program->analyze || (program->analyze_assets && reference.kind == SEMANTIC_ASSET_PATH);
    return !record || VECTOR_PUSH(&program->references, reference) ||
           out_of_memory(diag, reference.source, reference.span);
}

static bool has_extension(Text path)
{
    return path.length >= 3 && memcmp(path.data + path.length - 3, ".bl", 3) == 0;
}

static char *resolve_source(const Program *program, const char *path)
{
    char *canonical = path_real(path, false);
    int failure = errno;
    if (!canonical && program->overlay.lookup && (failure == ENOENT || failure == ENOTDIR)) {
        char *normalized = NULL;
        Text ignored;
        if (!path_normalize(text_from_cstr(path), &normalized) && path_root_length(normalized) &&
            program->overlay.lookup(program->overlay.context, normalized, &ignored)) {
            return normalized;
        }
        free(normalized);
    }
    errno = failure;
    return canonical;
}

static char *resolve_import(const Program *program, const char *directory, Text path)
{
    char *candidate = path_combine(directory, path);
    if (!candidate) {
        errno = ENOMEM;
        return NULL;
    }
    if (!has_extension(path)) {
        size_t length = strlen(candidate);
        char *extended = length <= SIZE_MAX - 4 ? realloc(candidate, length + 4) : NULL;
        if (!extended) {
            free(candidate);
            errno = ENOMEM;
            return NULL;
        }
        candidate = extended;
        memcpy(candidate + length, ".bl", 4);
    }
    char *canonical = resolve_source(program, candidate);
    int error = errno;
    free(candidate);
    errno = error;
    return canonical;
}

static bool valid_import_path(Text path)
{
    if (!path.length || path.data[path.length - 1] == '/') {
        return false;
    }
    for (size_t i = 0; i < path.length; ++i) {
        unsigned char c = (unsigned char)path.data[i];
        if (c < 0x20 || c == '\\' || c == ':') {
            return false;
        }
    }
    return true;
}

Text import_alias(const Node *statement)
{
    if (statement->as.import.alias.length) return statement->as.import.alias;
    Text path = statement->as.import.path;
    if (has_extension(path)) {
        path.length -= 3;
    }
    size_t start = path.length;
    while (start && path.data[start - 1] != '/') {
        --start;
    }
    return (Text){path.data + start, path.length - start};
}

static bool valid_alias(Text alias)
{
    Source source = {.path = "<alias>", .data = alias.data, .length = alias.length};
    Diagnostic diag = {0};
    Lexer lexer = {.source = &source, .diag = &diag};
    Token token = lexer_next(&lexer);
    return token.kind == TOK_NAME && token.span.start == 0 && token.span.end == alias.length;
}

static void import_error(Diagnostic *diag, const Source *source, Span span, Text path, const char *reason)
{
    Text suffix = path_diagnostic_suffix(path, 320);
    diagnostic_set(diag, source, span, "BL3001", "cannot resolve import '%s%.*s': %s",
                   suffix.length == path.length ? "" : "...", (int)suffix.length, suffix.data, reason);
}

// Inspect the parent only after resolution failed. Never use this probe to select a module.
static const char *missing_import(const char *root, const char *base, Text path, bool relative)
{
    size_t length = path.length;
    while (length && path.data[length - 1] != '/') --length;
    if (!length) return "file not found";
    char *parent = path_combine(base, (Text){path.data, length - 1});
    if (!parent) return "out of memory checking import directory";
    char *directory = path_real(parent, true);
    int failure = errno;
    free(parent);
    if (!directory) {
        if (failure == ENOENT) {
            return relative ? "directory not found in relative path" : "directory not found under project root";
        }
        return failure == ENOTDIR || failure == EINVAL ? "path component is not a directory" : strerror(failure);
    }
    bool inside = path_contains(root, directory);
    free(directory);
    return inside ? "file not found" : "path resolves outside project root";
}

static void source_error(Diagnostic *diag, const Source *importer, const Node *statement,
                         const char *path, const char *operation, int failure)
{
    const char *reason = failure ? strerror(failure) : "filesystem error";
    if (statement) {
        import_error(diag, importer, statement->span, statement->as.import.path, reason);
    } else {
        diagnostic_set(diag, NULL, (Span){0}, "BL3001", "cannot %s '%s': %s", operation, path, reason);
    }
}

static bool read_source(Program *program, Module *module, const Source *importer,
                        const Node *statement, Diagnostic *diag)
{
    Span span = statement ? statement->span : (Span){0};
    Text buffer;
    if (program->overlay.lookup && program->overlay.lookup(program->overlay.context, module->source.path, &buffer)) {
        char *data = buffer.length < SIZE_MAX ? malloc(buffer.length + 1) : NULL;
        if (!data) {
            return out_of_memory(diag, importer, span);
        }
        if (buffer.length) {
            memcpy(data, buffer.data, buffer.length);
        }
        data[buffer.length] = '\0';
        module->source.data = data;
        module->source.length = buffer.length;
        return true;
    }
    FILE *file = path_open_read(module->source.path);
    if (!file) {
        source_error(diag, importer, statement, module->source.path, "open", errno);
        return false;
    }
    char *data = NULL;
    size_t capacity = 0, length = 0;
    char block[8192];
    bool ok = true;
    size_t count;
    while ((count = fread(block, 1, sizeof block, file)) != 0) {
        if (length > SIZE_MAX - count - 1 || !reserve(&data, &capacity, length + count + 1, 1)) {
            ok = out_of_memory(diag, importer, span);
            break;
        }
        memcpy(data + length, block, count);
        length += count;
    }
    if (ok && ferror(file)) {
        source_error(diag, importer, statement, module->source.path, "read", errno);
        ok = false;
    }
    if (fclose(file) != 0 && ok) {
        source_error(diag, importer, statement, module->source.path, "close", errno);
        ok = false;
    }
    if (!ok) {
        free(data);
        return false;
    }
    if (!data) {
        data = calloc(1, 1);
        if (!data) {
            return out_of_memory(diag, importer, span);
        }
    }
    data[length] = '\0';
    module->source.data = data;
    module->source.length = length;
    return true;
}

static Module *load_module(Program *program, char *path, const Source *importer, const Node *statement,
                           Diagnostic *diag, unsigned depth);

static Module *load_project_import(Program *program, Module *from, const Node *statement,
                                   Diagnostic *diag, unsigned depth)
{
    Text path = statement->as.import.path;
    bool bare = !statement->as.import.quoted;
    const char *base = program->root;
    char *directory = NULL;
    if (path.data[0] == '/') {
        ++path.data;
        --path.length;
    } else {
        directory = path_directory(from->source.path);
        if (!directory) {
            out_of_memory(diag, &from->source, statement->span);
            return NULL;
        }
        base = directory;
    }
    char *resolved = resolve_import(program, base, path);
    int failure = errno;
    if (bare && directory && strcmp(directory, program->root) != 0 &&
        (resolved || failure == ENOENT || failure == ENOTDIR)) {
        char *other = resolve_import(program, program->root, path);
        int other_failure = errno;
        if (resolved && other && strcmp(resolved, other) != 0) {
            diagnostic_set(diag, &from->source, statement->span, "BL3001",
                           "ambiguous import '%.*s'; choose a quoted project or relative path",
                           (int)path.length, path.data);
        } else if (!resolved && other) {
            resolved = other;
            other = NULL;
        } else if (!other && other_failure != ENOENT && other_failure != ENOTDIR) {
            diagnostic_set(diag, &from->source, statement->span, "BL3001",
                           "cannot check project-root module '%.*s': %s",
                           (int)path.length, path.data, strerror(other_failure));
        }
        free(other);
    }
    Text written = statement->as.import.path;
    if (!resolved && !diag->code) {
        const char *reason;
        if (failure == ENOENT && bare) {
            reason = "module not found among built-ins, beside the importing file or at the project root";
        } else if (failure == ENOENT) {
            reason = missing_import(program->root, base, path, directory != NULL);
        } else if (failure == ENOTDIR) {
            reason = "path component is not a directory";
        } else if (failure == EINVAL) {
            reason = "invalid path or target is not a regular file";
        } else {
            reason = strerror(failure);
        }
        import_error(diag, &from->source, statement->span, written, reason);
        if (failure == ENOENT || failure == ENOTDIR) {
            diag->help = bare ? "Check the module name or quote a path to its .bl file." :
                directory ? "Check the path relative to the importing file. A leading / starts at the project root." :
                            "Check the path from the project root and the configured root directory.";
        }
    }
    free(directory);
    if (diag->code) {
        free(resolved);
        return NULL;
    }
    return load_module(program, resolved, &from->source, statement, diag, depth + 1);
}

static bool link_imports(Program *program, Module *module, Diagnostic *diag, unsigned depth)
{
    Import **tail = &module->imports;
    for (const Node *stmt = module->statements; stmt; stmt = stmt->next) {
        if (stmt->kind != AST_IMPORT) {
            continue;
        }
        if (!valid_import_path(stmt->as.import.path)) {
            Span path = stmt->as.import.path_span;
            diagnostic_set(diag, &module->source, stmt->span, "BL3001",
                           "invalid import path %.*s: use a nonempty file path with forward slashes",
                           (int)(path.end - path.start), module->source.data + path.start);
            goto import_failed;
        }
        Text alias = import_alias(stmt);
        Span span = stmt->as.import.alias.length ? stmt->as.import.alias_span : stmt->span;
        if (!valid_alias(alias)) {
            diagnostic_set(diag, &module->source, span, "BL3001",
                           "import '%.*s' requires an explicit identifier alias",
                           (int)stmt->as.import.path.length, stmt->as.import.path.data);
            goto import_failed;
        }
        if (module_import(module, alias)) {
            diagnostic_set(diag, &module->source, span, "BL3001", "duplicate import alias '%.*s'",
                           (int)alias.length, alias.data);
            goto import_failed;
        }
        Import *import = arena_alloc(&program->arena, sizeof *import);
        if (!import) {
            return out_of_memory(diag, &module->source, span);
        }
        import->alias = alias;
        import->declaration = stmt;
        import->library = stmt->as.import.quoted ? NULL : native_library(stmt->as.import.path);
        if (!import->library) {
            import->module = load_project_import(program, module, stmt, diag, depth);
            if (!import->module) {
                goto import_failed;
            }
        }
        *tail = import;
        tail = &import->next;
        if (program->analyze && import->module &&
            !program_reference(program, diag, (SemanticReference){.source = &module->source,
                .span = stmt->as.import.path_span, .target = &import->module->source,
                .name = stmt->as.import.path, .kind = SEMANTIC_IMPORT_PATH, .callable = NO_INDEX})) {
            return false;
        }
        if (program->analyze &&
            !program_reference(program, diag, (SemanticReference){.source = &module->source,
                .span = stmt->as.import.alias.length ? span : stmt->as.import.path_span,
                .target = stmt->as.import.alias.length ? &module->source : NULL,
                .target_span = stmt->as.import.alias_span, .name = alias,
                .kind = stmt->as.import.alias.length ? SEMANTIC_MODULE : SEMANTIC_IMPORT_PATH,
                .callable = NO_INDEX, .declaration = true})) {
            return false;
        }
        continue;

import_failed:
        // Only skip the failed edge. A parse or allocation failure still aborts loading.
        if ((!program->collect_import_errors && !program->recover_analysis) || diag->source != &module->source ||
            !diag->code || strcmp(diag->code, "BL3001") != 0) {
            return false;
        }
        if (!program->recover_analysis && !VECTOR_PUSH(&program->import_errors, *diag)) return false;
        *diag = (Diagnostic){0};
    }
    return true;
}

static Module *load_module(Program *program, char *path, const Source *importer, const Node *statement,
                           Diagnostic *diag, unsigned depth)
{
    Span span = statement ? statement->span : (Span){0};
    Text name = statement ? statement->as.import.path : text_from_cstr(path);
    if (!path_contains(program->root, path)) {
        if (statement) {
            import_error(diag, importer, span, name, "path resolves outside project root");
        } else {
            diagnostic_set(diag, importer, span, "BL3001", "path resolves outside project root: '%s'", path);
        }
        free(path);
        return NULL;
    }
    for (Module *module = program->modules; module; module = module->next) {
        if (strcmp(module->source.path, path) == 0) {
            if (module->loading) {
                import_error(diag, importer, span, name, "circular import");
                free(path);
                return NULL;
            }
            free(path);
            return module;
        }
    }
    if (depth >= MAX_IMPORT_DEPTH) {
        diagnostic_set(diag, importer, span, "BL3001", "import nesting exceeds %d at '%.*s'",
                       MAX_IMPORT_DEPTH, (int)name.length, name.data);
        free(path);
        return NULL;
    }
    Module *module = arena_alloc(&program->arena, sizeof *module);
    if (!module) {
        free(path);
        out_of_memory(diag, importer, span);
        return NULL;
    }
    module->source.path = path;
    module->initializer = NO_INDEX;
    if (!read_source(program, module, importer, statement, diag)) {
        free(path);
        return NULL;
    }
    module->next = program->modules;
    program->modules = module;
    module->loading = true;
    Diagnostic recovery = {0};
    Diagnostic *syntax = program->recover_analysis ? &recovery : diag;
    BuiltinTypeUses builtin_types = {0};
    SourceParseOptions options = {.builtin_types = program->analyze ? &builtin_types : NULL,
                                  .recover_syntax = program->recover_analysis};
    bool parsed = parse_source_options(&module->source, &program->arena, &program->types, syntax,
                                       &module->statements, options);
    for (size_t i = 0; i < builtin_types.count; ++i) {
        BuiltinTypeUse use = builtin_types.data[i];
        if (!program_reference(program, diag, (SemanticReference){.source = &module->source, .span = use.span,
                .name = text_from_cstr(type_name(use.type)), .type = use.type, .kind = SEMANTIC_TYPE,
                .callable = NO_INDEX, .native = true})) {
            free(builtin_types.data);
            return NULL;
        }
    }
    free(builtin_types.data);
    if (!parsed && (!program->recover_analysis || (recovery.code && strcmp(recovery.code, "BL0001") == 0))) {
        if (syntax != diag) {
            *diag = recovery;
        }
        return NULL;
    }
    if (!link_imports(program, module, diag, depth)) {
        return NULL;
    }
    module->loading = false;
    module->order_index = program->order.count;
    if (!VECTOR_PUSH(&program->order, module)) {
        out_of_memory(diag, importer, span);
        return NULL;
    }
    return module;
}

bool program_load(Program *program, const char *entry, const char *root, Diagnostic *diag)
{
    Span span = {0};
    if (!has_extension(text_from_cstr(entry))) {
        diagnostic_set(diag, NULL, span, "BL3001", "entry file must have a .bl extension");
        return false;
    }
    char *path = resolve_source(program, entry);
    if (!path) {
        diagnostic_set(diag, NULL, span, "BL3001", "cannot resolve entry '%s': %s",
                       entry, strerror(errno));
        return false;
    }
    program->root = root ? path_real(root, true) : path_directory(path);
    if (!program->root) {
        free(path);
        diagnostic_set(diag, NULL, span, "BL3001", "cannot resolve project root: %s",
                       root ? strerror(errno) : "out of memory");
        return false;
    }
    program->entry = load_module(program, path, NULL, NULL, diag, 0);
    if (program->entry && program->import_errors.count) {
        // Keep the final error in the usual failure slot. Never compile a partial graph.
        *diag = program->import_errors.data[--program->import_errors.count];
        program->entry = NULL;
    }
    if (program->entry) {
        program->startup_count = program->order.count;
    }
    return program->entry != NULL;
}

static bool copy_indices(void *target, size_t *capacity, const void *source, size_t count, size_t width)
{
    if (!count) {
        return true;
    }
    if (!reserve(target, capacity, count, width)) {
        return false;
    }
    void *data;
    memcpy(&data, target, sizeof data);
    memcpy(data, source, count * width);
    return true;
}

#define COPY_INDICES(index) \
    (copy_indices(&stage->index.data, &stage->index.capacity, base->index.data, base->index.count, \
                  sizeof *base->index.data) && (stage->index.count = base->index.count, true))

bool program_stage_scene(Program *stage, const Program *base, const Types *live_types, Text path,
                         Module **entry, Diagnostic *diag)
{
    if (path.length > 4096 || !valid_import_path(path) || !has_extension(path)) {
        diagnostic_set(diag, NULL, (Span){0}, "BL3001", "scene path must name a project .bl file");
        return false;
    }
    if (path.data[0] == '/') {
        ++path.data;
        --path.length;
    }
    char *resolved = resolve_import(base, base->root, path);
    if (!resolved) {
        int error = errno;
        Text suffix = path_diagnostic_suffix(path, 320);
        diagnostic_set(diag, NULL, (Span){0}, "BL3001", "cannot resolve scene '%s%.*s': %s",
                       suffix.length == path.length ? "" : "...", (int)suffix.length, suffix.data, strerror(error));
        return false;
    }
    for (Module *module = base->modules; module; module = module->next) {
        if (strcmp(module->source.path, resolved) == 0) {
            free(resolved);
            *entry = module;
            return true;
        }
    }
    if (!stage) {
        free(resolved);
        return false;
    }
    *stage = (Program){
        .root = base->root, .entry = base->entry, .modules = base->modules, .borrowed_modules = base->modules,
        .startup_count = base->startup_count, .from_image = base->from_image,
        .borrowed_functions = base->functions.count, .borrowed_order = base->order.count,
        .borrowed_types = live_types->count, .borrowed_root = true,
        .debug_info = base->debug_info, .extended_scene_data = base->extended_scene_data,
        .string_addition = base->string_addition, .scene_inspection = base->scene_inspection,
    };
    for (size_t i = 0; i < LIFECYCLE_COUNT; ++i) {
        stage->lifecycle[i] = base->lifecycle[i];
    }
    if (!COPY_INDICES(order) || !COPY_INDICES(functions) || !COPY_INDICES(globals) ||
        !COPY_INDICES(constants) || !COPY_INDICES(warnings) || !types_clone(&stage->types, live_types)) {
        free(resolved);
        return out_of_memory(diag, NULL, (Span){0});
    }
    *entry = load_module(stage, resolved, NULL, NULL, diag, 0);
    return *entry && program_compile_modules(stage, diag);
}

#undef COPY_INDICES
