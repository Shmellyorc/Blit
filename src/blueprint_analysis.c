#include "blueprint_analysis.h"
#include "paths.h"
#include "ui_blueprint_project.h"

#include <stdlib.h>
#include <string.h>

struct BlueprintCheck {
    BlueprintOrigin origin;
    const Source *source;
    Span span;
    Text name;
    BlueprintCheck *next;
};

struct BlueprintMutation {
    Text path;
    bool prefix;
    BlueprintMutation *next;
};

static Text copy_text(Arena *arena, Text text)
{
    char *copy = arena_alloc(arena, text.length + 1);
    if (copy && text.length) memcpy(copy, text.data, text.length);
    return (Text){copy, copy ? text.length : 0};
}

bool blueprint_origin_known(BlueprintOrigin origin)
{
    if (!origin.asset || origin.asset->may_change) return false;
    for (const BlueprintGuard *guard = origin.guard; guard; guard = guard->previous)
        if (*guard->assigned) return false;
    return true;
}

static bool matches_mutation(const BlueprintMutation *mutation, Text path)
{
    if (!mutation->path.length) return true;
    if (!mutation->prefix || mutation->path.length == path.length) return text_equal(mutation->path, path);
    return path.length > mutation->path.length && path.data[mutation->path.length] == '/' &&
           memcmp(mutation->path.data, path.data, mutation->path.length) == 0;
}

static Text project_relative(const char *base, const char *path)
{
    size_t prefix = strlen(base);
    if (path[prefix] == '/') ++prefix;
    return text_from_cstr(path + prefix);
}

bool blueprint_mark_mutable(Program *program, Text path, bool prefix, const Source *source, Span span, Diagnostic *diag)
{
    if (!program->root || program->from_image || (!prefix && path.data && !ui_blueprint_path(path))) return true;
    Text relative = {0};
    char *normal = NULL, *base = NULL;
    if (path.data && (path_project(program->root, path, &normal) ||
        path_project(program->root, text_from_cstr("."), &base) || !path_contains(base, normal))) {
        free(normal);
        free(base);
        return true;
    }
    if (normal) relative = project_relative(base, normal);
    BlueprintMutation *mutation = arena_alloc(&program->arena, sizeof *mutation);
    if (mutation) {
        mutation->path = copy_text(&program->arena, relative.length ? relative : text_from_cstr(""));
        mutation->prefix = prefix;
    }
    free(normal);
    free(base);
    if (!mutation || !mutation->path.data) {
        diagnostic_set(diag, source, span, "BL0001", "cannot record the UI blueprint storage change");
        return false;
    }
    mutation->next = program->blueprint_mutations;
    program->blueprint_mutations = mutation;
    for (BlueprintAsset *asset = program->blueprint_assets; asset; asset = asset->next)
        asset->may_change |= matches_mutation(mutation, asset->path);
    return true;
}

UiKind blueprint_origin_kind(BlueprintOrigin origin)
{
    return origin.asset ? (UiKind)origin.asset->kinds[origin.node] : UI_CONTROL_COUNT;
}

static bool index_blueprint(Arena *arena, BlueprintAsset *asset, const UiBlueprint *source)
{
    UiBlueprint *index = &asset->index;
    asset->kinds = arena_alloc(arena, source->node_count);
    if (!asset->kinds) return false;
    for (uint32_t i = 0; i < source->node_count; ++i) asset->kinds[i] = (uint8_t)source->nodes[i].kind;
    index->ref_count = index->string_count = source->ref_count;
    if (!source->ref_count) return true;
    index->refs = arena_alloc(arena, source->ref_count * sizeof *index->refs);
    index->strings = arena_alloc(arena, source->ref_count * sizeof *index->strings);
    if (!index->refs || !index->strings) return false;
    for (uint32_t i = 0; i < source->ref_count; ++i) {
        index->refs[i] = source->refs[i];
        index->refs[i].name = i;
        index->strings[i] = copy_text(arena, source->strings[source->refs[i].name]);
        if (!index->strings[i].data) return false;
    }
    return true;
}

BlueprintOrigin blueprint_asset_origin(Program *program, Text name, const Source *source, Span span, Diagnostic *diag)
{
    if (!program->root || !name.length || !ui_blueprint_path(name) || program->from_image) return (BlueprintOrigin){0};
    char *base = NULL, *path = NULL;
    BlueprintAsset *asset = NULL;
    if (path_project(program->root, text_from_cstr("."), &base) ||
        path_project(program->root, name, &path) || !path_contains(base, path)) goto done;
    Text relative = project_relative(base, path);
    for (asset = program->blueprint_assets; asset; asset = asset->next)
        if (text_equal(asset->path, relative)) goto done;
    asset = arena_alloc(&program->arena, sizeof *asset);
    if (!asset || !(asset->path = copy_text(&program->arena, relative)).data) goto memory_error;
    asset->next = program->blueprint_assets;
    program->blueprint_assets = asset;
    for (const BlueprintMutation *effect = program->blueprint_mutations; effect; effect = effect->next)
        asset->may_change |= matches_mutation(effect, asset->path);
    char *file = file_project_asset_path(program->root, relative);
    if (file) {
        FileBytes bytes = {0};
        UiBlueprint definition = {0};
        const char *failure = ui_blueprint_read_file(file, &bytes);
        if (!failure) failure = ui_blueprint_decode(&bytes, &definition);
        bool indexed = failure || index_blueprint(&program->arena, asset, &definition);
        if (!failure && indexed) {
            asset->file = copy_text(&program->arena, text_from_cstr(file)).data;
            indexed = asset->file != NULL;
        }
        ui_blueprint_destroy(&definition);
        free(bytes.data);
        free(file);
        if (!indexed) goto memory_error;
    }
    goto done;

memory_error:
    diagnostic_set(diag, source, span, "BL0001", "cannot index exposed UI blueprint references");
    asset = NULL;
done:
    free(base);
    free(path);
    return (BlueprintOrigin){.asset = asset && asset->file ? asset : NULL};
}

bool blueprint_check_reference(Program *program, BlueprintOrigin origin, Text name,
                               const Source *source, Span span, Diagnostic *diag)
{
    BlueprintCheck *check = arena_alloc(&program->arena, sizeof *check);
    if (!check) {
        diagnostic_set(diag, source, span, "BL0001", "cannot record the UI blueprint reference");
        return false;
    }
    *check = (BlueprintCheck){.origin = origin, .source = source, .span = span, .name = name};
    if (program->last_blueprint_check) program->last_blueprint_check->next = check;
    else program->blueprint_checks = check;
    program->last_blueprint_check = check;
    return true;
}

bool blueprint_validate_references(Program *program, Diagnostic *diag)
{
    for (const BlueprintCheck *check = program->blueprint_checks; check; check = check->next) {
        if (!blueprint_origin_known(check->origin)) continue;
        Text path = check->origin.asset->path;
        diagnostic_set(diag, check->source, check->span, "BL2002",
                       "UI blueprint '%.*s' has no exposed reference '%.*s' in this scope",
                       (int)path.length, path.data, (int)check->name.length, check->name.data);
        return false;
    }
    return true;
}
