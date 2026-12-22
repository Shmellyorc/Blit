#include "ui_blueprint_project.h"
#include "heap.h"
#include "paths.h"
#include "ui_asset.h"
#include "blit_defs.h"
#include "ui_contract.h"
#include "ui_theme_asset.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    Text path;
    Text *children;
    size_t count, next;
    bool shared_affected;
} DependencyFrame;

typedef struct {
    const char *root;
    Text draft_path;
    const UiBlueprint *draft;
    Text changed;
    FileNames *dependents;
    bool authoring;
    Heap heap;
    Value visited;
    Arena paths;
    struct {
        DependencyFrame *data;
        size_t count, capacity;
    } stack;
} DependencyGraph;

bool ui_blueprint_path(Text path)
{
    return path.length > 3 && memcmp(path.data + path.length - 3, ".ui", 3) == 0;
}

const char *ui_blueprint_read_file(const char *file, FileBytes *bytes)
{
    int status = ui_asset_read_local(file, UI_BLUEPRINT_SIZE_LIMIT, bytes);
    return status == EFBIG ? "UI blueprint exceeds its file size limit" :
           status ? "cannot read UI blueprint asset" : NULL;
}

const char *ui_blueprint_read_project(const char *root, Text path, UiBlueprint *definition)
{
    if (!ui_blueprint_path(path)) return "expected a project-relative .ui asset";
    char *file = file_project_asset_path(root, path);
    if (!file) return "cannot resolve blueprint as a project-relative regular file";
    FileBytes bytes = {0};
    const char *error = ui_blueprint_read_file(file, &bytes);
    if (!error) error = ui_blueprint_decode(&bytes, definition);
    free(bytes.data);
    free(file);
    return error;
}

static const char *check_shared_revisions(const char *root, const UiBlueprint *definition, StringBuilder *detail)
{
    if (!definition->metadata_count) return NULL;
    bool *checked = calloc(definition->blob_count, sizeof *checked);
    if (!checked) return "out of memory checking shared definitions";
    const char *failure = NULL;
    Heap heap = {0};
    for (uint32_t i = 0; i < definition->metadata_count && !failure; ++i) {
        UiBlueprintMetadata entry = definition->metadata[i];
        if (entry.kind != UI_BLUEPRINT_CONTRACT || checked[entry.blob]) continue;
        checked[entry.blob] = true;
        Value contract;
        failure = ui_contract_decode(&definition->blobs[entry.blob], &heap, 0, (AllocationSite){0}, &contract);
        if (failure) break;
        Value references = ui_contract_field(&heap, contract, "shared");
        size_t count = 0;
        if (references.kind == VALUE_ARRAY) heap_count(&heap, references, &count);
        for (size_t j = 0; j < count && !failure; ++j) {
            Value ref;
            heap_array_get(&heap, references, j, &ref);
            Value path_value = ui_contract_field(&heap, ref, "path");
            Value revision = ui_contract_field(&heap, ref, "revision");
            if (value_type(path_value) != TYPE_STRING || value_type(revision) != TYPE_STRING) {
                failure = "invalid shared definition dependency";
                break;
            }
            Text path = value_string_text(path_value);
            char observed[UI_ASSET_REVISION_SIZE];
            failure = ui_asset_revision(root, path, observed);
            if (!failure && !text_equal(value_string_text(revision), text_from_cstr(observed)))
                failure = "shared definition changed; rebuild dependent blueprints";
            if (failure) string_builder_append(detail, path);
        }
        ui_contract_release_value(&heap, contract);
    }
    heap_destroy(&heap);
    free(checked);
    return failure;
}

const char *ui_blueprint_check_resources(const char *root, const UiBlueprint *definition, StringBuilder *detail)
{
    for (uint32_t i = 0; i < definition->resource_count; ++i) {
        Text asset = definition->strings[definition->resources[i].path];
        if (definition->resources[i].kind == UI_BLUEPRINT_THEME) {
            FileBytes bytes = {0};
            UiThemeDefinition theme = {0};
            StringBuilder resource = {0};
            const char *error = ui_theme_read_project(root, asset, &bytes, &theme);
            if (!error) error = ui_theme_check_resources(root, &theme, &resource);
            if (error) {
                string_builder_append(detail, asset);
                if (resource.string) {
                    string_builder_append(detail, text_from_cstr(" -> "));
                    string_builder_append(detail, string_text(resource.string));
                }
            }
            string_builder_destroy(&resource);
            arena_destroy(&theme.arena);
            free(bytes.data);
            if (error) return error;
            continue;
        }
        char *file = file_project_asset_path(root, asset);
        if (!file) {
            string_builder_append(detail, asset);
            return "cannot resolve UI blueprint resource";
        }
        free(file);
    }
    return check_shared_revisions(root, definition, detail);
}

static bool append_chain(StringBuilder *detail, const DependencyGraph *graph, size_t first, Text last)
{
    Text arrow = text_from_cstr(" -> ");
    for (size_t i = first; i < graph->stack.count; ++i) {
        if (!string_builder_append(detail, graph->stack.data[i].path) || !string_builder_append(detail, arrow))
            return false;
    }
    return string_builder_append(detail, last);
}

static const char *visit_dependency(DependencyGraph *graph, Text path, StringBuilder *detail)
{
    Value state;
    if (heap_dict_get(&graph->heap, graph->visited, value_string(path), &state) != HEAP_OK)
        return "cannot look up UI blueprint dependency";
    int64_t active;
    if (value_as_integer(state, &active)) {
        if (active < 0) return NULL;
        if (!append_chain(detail, graph, (size_t)active, path)) return "out of memory reporting UI blueprint cycle";
        return "circular UI blueprint dependency";
    }
    UiBlueprint loaded = {0};
    const UiBlueprint *definition = &loaded;
    const char *error = NULL;
    if (graph->draft && text_equal(path, graph->draft_path)) definition = graph->draft;
    else error = ui_blueprint_read_project(graph->root, path, &loaded);
    if (error) {
        if (graph->authoring) return NULL;
        if (!append_chain(detail, graph, 0, path)) return "out of memory reporting UI blueprint path";
        return error;
    }
    StringBuilder resource = {0};
    if (!graph->dependents && !graph->authoring) error = ui_blueprint_check_resources(graph->root, definition, &resource);
    if (error) {
        bool described = append_chain(detail, graph, 0, path) &&
                         string_builder_append(detail, text_from_cstr(" -> ")) &&
                         string_builder_append(detail, resource.string ? string_text(resource.string) : (Text){0});
        string_builder_destroy(&resource);
        ui_blueprint_destroy(&loaded);
        return described ? error : "out of memory reporting UI blueprint resource";
    }
    size_t count = 0;
    Text *children = definition->component_count ? malloc(definition->component_count * sizeof *children) : NULL;
    if (definition->component_count && !children) error = "out of memory reading UI blueprint dependencies";
    for (uint32_t i = 0; !error && i < definition->component_count; i = ui_blueprint_next_component(definition, i)) {
        Text name = definition->strings[definition->components[i].path];
        char *copy = arena_alloc(&graph->paths, name.length + 1);
        if (!copy) {
            error = "out of memory retaining UI blueprint dependency path";
            break;
        }
        memcpy(copy, name.data, name.length);
        children[count++] = (Text){copy, name.length};
    }
    bool shared_affected = false;
    if (graph->dependents && (!graph->changed.length || blit_defs_path(graph->changed))) {
        for (uint32_t i = 0; i < definition->resource_count && !shared_affected; ++i) {
            const UiBlueprintResource *record = &definition->resources[i];
            if (record->kind != UI_BLUEPRINT_DEFINITIONS) continue;
            Text name = definition->strings[record->path];
            char *file = file_project_asset_path(graph->root, name);
            shared_affected = !graph->changed.length || text_equal(name, graph->changed) || !file;
            free(file);
        }
    }
    ui_blueprint_destroy(&loaded);
    Value depth = {.kind = VALUE_INT, .as.integer = (int64_t)graph->stack.count};
    if (!error && heap_dict_set(&graph->heap, graph->visited, value_string(path), depth, TYPE_INT) != HEAP_OK)
        error = "out of memory indexing UI blueprint dependencies";
    if (!error && !VECTOR_PUSH(&graph->stack, ((DependencyFrame){path, children, count, 0, shared_affected})))
        error = "out of memory walking UI blueprint dependencies";
    if (error) free(children);
    return error;
}

static const char *complete_dependency(DependencyGraph *graph, const DependencyFrame *frame)
{
    bool changed = graph->dependents && text_equal(frame->path, graph->changed);
    bool affected = changed || frame->shared_affected || (graph->dependents && !graph->changed.length && frame->count != 0);
    for (size_t i = 0; graph->dependents && !affected && i < frame->count; ++i) {
        Value child;
        if (heap_dict_get(&graph->heap, graph->visited, value_string(frame->children[i]), &child) != HEAP_OK)
            return "cannot look up UI blueprint dependency";
        affected = child.kind == VALUE_INT && child.as.integer == -2;
    }
    if (affected && !changed) {
        char *copy = path_combine("", frame->path);
        if (!copy || !VECTOR_PUSH(graph->dependents, copy)) {
            free(copy);
            return "out of memory ordering dependent UI blueprints";
        }
    }
    Value complete = {.kind = VALUE_INT, .as.integer = affected ? -2 : -1};
    return heap_dict_set(&graph->heap, graph->visited, value_string(frame->path), complete, TYPE_INT) == HEAP_OK ?
           NULL : "cannot record qualified UI blueprint dependency";
}

static const char *walk_dependencies(DependencyGraph *graph, Text path, StringBuilder *detail)
{
    if (graph->visited.kind != VALUE_DICT &&
        heap_make_dict(&graph->heap, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &graph->visited) != HEAP_OK)
        return "out of memory indexing UI blueprint dependencies";
    const char *error = visit_dependency(graph, path, detail);
    while (!error && graph->stack.count) {
        DependencyFrame *frame = &graph->stack.data[graph->stack.count - 1];
        if (frame->next < frame->count) {
            error = visit_dependency(graph, frame->children[frame->next++], detail);
        } else {
            error = complete_dependency(graph, frame);
            free(frame->children);
            --graph->stack.count;
        }
    }
    return error;
}

static void destroy_graph(DependencyGraph *graph)
{
    for (size_t i = 0; i < graph->stack.count; ++i) free(graph->stack.data[i].children);
    free(graph->stack.data);
    heap_destroy(&graph->heap);
    arena_destroy(&graph->paths);
}

const char *ui_blueprint_check_asset(const char *root, Text path, const UiBlueprint *draft, StringBuilder *detail)
{
    DependencyGraph graph = {.root = root, .draft_path = path, .draft = draft};
    const char *error = walk_dependencies(&graph, path, detail);
    destroy_graph(&graph);
    return error;
}

const char *ui_blueprint_check_structure(const char *root, Text path, const UiBlueprint *draft, StringBuilder *detail)
{
    DependencyGraph graph = {.root = root, .draft_path = path, .draft = draft, .authoring = true};
    const char *error = walk_dependencies(&graph, path, detail);
    destroy_graph(&graph);
    return error;
}

const char *ui_blueprint_dependents(const char *root, const FileNames *assets, Text changed,
                                   FileNames *ordered, StringBuilder *detail)
{
    DependencyGraph graph = {.root = root, .changed = changed, .dependents = ordered};
    const char *error = changed.length && !blit_defs_path(changed) ? walk_dependencies(&graph, changed, detail) : NULL;
    for (size_t i = 0; !error && i < assets->count; ++i) {
        Text path = text_from_cstr(assets->data[i]);
        if (ui_blueprint_path(path)) error = walk_dependencies(&graph, path, detail);
    }
    destroy_graph(&graph);
    return error;
}
