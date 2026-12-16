#include "ui_blueprint_project.h"
#include "heap.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    Text path;
    Text *children;
    size_t count, next;
} DependencyFrame;

typedef struct {
    const char *root;
    Text draft_path;
    const UiBlueprint *draft;
    Text changed;
    FileNames *dependents;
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
    FileStream input;
    int status = file_open(file, FILE_MODE_READ, &input);
    if (!status) {
        status = file_read(&input, UI_BLUEPRINT_SIZE_LIMIT, true, bytes);
        int closed = file_close(&input);
        if (!status) status = closed;
    }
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

Text ui_blueprint_missing_resource(const char *root, const UiBlueprint *definition)
{
    for (uint32_t i = 0; i < definition->resource_count; ++i) {
        Text asset = definition->strings[definition->resources[i].path];
        char *file = file_project_asset_path(root, asset);
        if (!file) return asset;
        free(file);
    }
    return (Text){0};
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
        if (!append_chain(detail, graph, 0, path)) return "out of memory reporting UI blueprint path";
        return error;
    }
    Text missing = graph->dependents ? (Text){0} : ui_blueprint_missing_resource(graph->root, definition);
    if (missing.length) {
        bool described = append_chain(detail, graph, 0, path) &&
                         string_builder_append(detail, text_from_cstr(" -> ")) && string_builder_append(detail, missing);
        ui_blueprint_destroy(&loaded);
        return described ? "cannot resolve UI blueprint resource" : "out of memory reporting UI blueprint resource";
    }
    size_t count = definition->component_count;
    Text *children = count ? malloc(count * sizeof *children) : NULL;
    if (count && !children) error = "out of memory reading UI blueprint dependencies";
    for (size_t i = 0; !error && i < count; ++i) {
        Text name = definition->strings[definition->components[i].path];
        char *copy = arena_alloc(&graph->paths, name.length + 1);
        if (!copy) {
            error = "out of memory retaining UI blueprint dependency path";
            break;
        }
        memcpy(copy, name.data, name.length);
        children[i] = (Text){copy, name.length};
    }
    ui_blueprint_destroy(&loaded);
    Value depth = {.kind = VALUE_INT, .as.integer = (int64_t)graph->stack.count};
    if (!error && heap_dict_set(&graph->heap, graph->visited, value_string(path), depth, TYPE_INT) != HEAP_OK)
        error = "out of memory indexing UI blueprint dependencies";
    if (!error && !VECTOR_PUSH(&graph->stack, ((DependencyFrame){path, children, count, 0})))
        error = "out of memory walking UI blueprint dependencies";
    if (error) free(children);
    return error;
}

static const char *complete_dependency(DependencyGraph *graph, const DependencyFrame *frame)
{
    bool changed = graph->dependents && text_equal(frame->path, graph->changed);
    bool affected = changed;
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

const char *ui_blueprint_check_draft(const char *root, Text path, const UiBlueprint *draft, StringBuilder *detail)
{
    DependencyGraph graph = {.root = root, .draft_path = path, .draft = draft};
    const char *error = walk_dependencies(&graph, path, detail);
    destroy_graph(&graph);
    return error;
}

const char *ui_blueprint_check_project(const char *root, const FileNames *assets, StringBuilder *detail)
{
    DependencyGraph graph = {.root = root};
    const char *error = NULL;
    for (size_t i = 0; !error && i < assets->count; ++i) {
        Text path = text_from_cstr(assets->data[i]);
        if (!ui_blueprint_path(path)) continue;
        error = walk_dependencies(&graph, path, detail);
    }
    destroy_graph(&graph);
    return error;
}

const char *ui_blueprint_dependents(const char *root, const FileNames *assets, Text changed,
                                   FileNames *ordered, StringBuilder *detail)
{
    DependencyGraph graph = {.root = root, .changed = changed, .dependents = ordered};
    const char *error = walk_dependencies(&graph, changed, detail);
    for (size_t i = 0; !error && i < assets->count; ++i) {
        Text path = text_from_cstr(assets->data[i]);
        if (ui_blueprint_path(path)) error = walk_dependencies(&graph, path, detail);
    }
    destroy_graph(&graph);
    return error;
}
