#include "ui_workspace.h"
#include "archive.h"
#include "json.h"
#include "paths.h"
#include "project_manifest.h"
#include "publish_manifest.h"
#include "ui_asset.h"
#include "blit_defs.h"
#include "ui_contract.h"
#include "ui_blueprint_author.h"
#include "ui_theme_asset.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MANIFEST_LIMIT ((size_t)1024 * 1024)
#define WORKSPACE_ENTRY_LIMIT ((size_t)100000)

static const char *const locations[] = {"assets", "blueprints", "components", "themes", "definitions"};

static bool workspace_suffix(Text path, const char *suffix)
{
    size_t length = strlen(suffix);
    return path.length > length && memcmp(path.data + path.length - length, suffix, length) == 0;
}

static bool relative_location(Text path)
{
    return text_equal(path, text_from_cstr(".")) || archive_path_valid(path);
}

static Value field(Heap *heap, Value object, const char *key)
{
    Value value = {0};
    if (object.kind == VALUE_DICT) heap_dict_get(heap, object, value_string(text_from_cstr(key)), &value);
    return value;
}

static Text string_field(Value value)
{
    return value_type(value) == TYPE_STRING ? value_string_text(value) : (Text){0};
}

static HeapStatus make_dict(UiWorkspaceContext context, Value *value)
{
    return heap_make_dict(context.heap, TYPE_ANY, TYPE_ANY, false, context.frame, context.site, value);
}

static HeapStatus make_array(UiWorkspaceContext context, Value *value)
{
    return heap_make_array(context.heap, TYPE_ANY, 0, context.frame, context.site, value);
}

static HeapStatus put(Heap *heap, Value collection, const char *key, Value value)
{
    return key ? heap_dict_insert(heap, collection, value_string(text_from_cstr(key)), value, TYPE_ANY, true) :
                 heap_array_add(heap, collection, value, true);
}

static HeapStatus put_text(Heap *heap, Value collection, const char *key, Text text)
{
    StringBuilder builder = {0};
    if (!string_builder_append(&builder, text)) {
        string_builder_destroy(&builder);
        return HEAP_NO_MEMORY;
    }
    Value value = string_builder_finish(&builder);
    HeapStatus status = put(heap, collection, key, value);
    value_release(value);
    return status;
}

static const char *validate_locations(Heap *heap, Value settings, const char *key, StringBuilder *detail)
{
    Value list = field(heap, settings, key);
    if (list.kind == VALUE_NIL) return NULL;
    size_t count;
    if (list.kind != VALUE_ARRAY || heap_count(heap, list, &count) != HEAP_OK)
        return "project asset locations must be arrays of project-relative paths";
    if (count > WORKSPACE_ENTRY_LIMIT) return "too many project asset locations";
    for (size_t i = 0; i < count; ++i) {
        Value entry = {0};
        heap_array_get(heap, list, i, &entry);
        Text path = string_field(entry);
        if (!relative_location(path)) {
            string_builder_append(detail, text_from_cstr(key));
            if (path.length) {
                string_builder_append(detail, text_from_cstr(" -> "));
                string_builder_append(detail, path);
            }
            return "invalid project-relative asset location";
        }
    }
    return NULL;
}

static bool in_range(Value value, double minimum, double maximum)
{
    int64_t integer;
    double number;
    if (value.kind == VALUE_FLOAT) number = value.as.decimal;
    else if (value_as_integer(value, &integer)) number = (double)integer;
    else return false;
    return isfinite(number) && number >= minimum && number <= maximum;
}

const char *ui_workspace_validate_settings(Heap *heap, Value settings, bool legacy, StringBuilder *detail)
{
    if (settings.kind != VALUE_DICT) return "expected a UI project settings object";
    if (legacy) {
        Value version = field(heap, settings, "version");
        int64_t number;
        if (!value_as_integer(version, &number) || number != 1) return "expected UI project version 1";
        if (!string_field(field(heap, settings, "name")).length) return "a UI project requires a nonempty name";
        Value id = field(heap, settings, "id");
        if (id.kind != VALUE_NIL && !string_field(id).length) return "project ID must be a nonempty string";
    }
    for (size_t i = 0; i < sizeof locations / sizeof *locations; ++i) {
        const char *failure = validate_locations(heap, settings, locations[i], detail);
        if (failure) return failure;
    }
    Value preview = field(heap, settings, "preview");
    if (preview.kind != VALUE_NIL && (preview.kind != VALUE_DICT ||
        !in_range(field(heap, preview, "width"), 1, 65536) ||
        !in_range(field(heap, preview, "height"), 1, 65536) ||
        !in_range(field(heap, preview, "scale"), 0.01, 64)))
        return "preview requires positive width, height and scale";
    Value snap = field(heap, settings, "snap");
    if (snap.kind != VALUE_NIL && (snap.kind != VALUE_DICT ||
        field(heap, snap, "enabled").kind != VALUE_BOOL || field(heap, snap, "alignment").kind != VALUE_BOOL ||
        !in_range(field(heap, snap, "grid"), 1, 65536)))
        return "snap requires enabled, alignment and a positive grid size";
    Value editor = field(heap, settings, "editor");
    if (editor.kind != VALUE_NIL && editor.kind != VALUE_DICT) return "editor preferences must be an object";
    Value associations = field(heap, settings, "resources");
    if (associations.kind == VALUE_NIL) return NULL;
    uint32_t iterator;
    if (associations.kind != VALUE_DICT || heap_iterator_open(heap, associations, &iterator) != HEAP_OK)
        return "resource associations must be an object of project-relative paths";
    const char *failure = NULL;
    for (;;) {
        bool available;
        Value key, entry;
        HeapStatus status = heap_iterator_next(heap, iterator, &available, &key, &entry);
        if (status != HEAP_OK) failure = heap_status_message(status);
        if (failure || !available) break;
        Text path = string_field(entry);
        if (!string_field(key).length || !archive_path_valid(path)) {
            string_builder_append(detail, path.length ? path : string_field(key));
            failure = "invalid project-relative resource association";
            break;
        }
    }
    heap_iterator_close(heap, iterator);
    return failure;
}

const char *ui_workspace_find_legacy(const char *root, char **manifest)
{
    FileNames entries = {0};
    int status = file_list(root, &entries);
    const char *failure = status ? strerror(status) : NULL;
    for (size_t i = 0; !failure && i < entries.count; ++i) {
        Text entry = text_from_cstr(entries.data[i]);
        if (!workspace_suffix(entry, ".uiproject")) continue;
        char *file = file_project_asset_path(root, entry);
        if (!file) failure = "UI project manifest must be a project-relative regular file";
        else if (*manifest) {
            free(file);
            failure = "multiple UI project manifests found; open a specific .uiproject file";
        } else *manifest = file;
    }
    file_names_destroy(&entries);
    return failure;
}

static const char *manifest_destination(const char *normalized, char **root, char **manifest)
{
    Text name = path_basename(normalized);
    if ((!project_manifest_canonical(normalized) && !workspace_suffix(name, ".uiproject")) || !archive_path_valid(name))
        return "expected blit.project or a legacy .uiproject manifest";
    char *directory = path_directory(normalized);
    *root = directory ? path_real(directory, true) : NULL;
    free(directory);
    if (!*root) return "cannot resolve UI project directory";
    *manifest = path_combine(*root, name);
    if (!*manifest) return "out of memory resolving UI project manifest";
    return NULL;
}

const char *ui_workspace_read(UiWorkspaceContext context, const char *manifest, Value *settings)
{
    FileStream stream;
    FileBytes bytes = {0};
    int status = file_open(manifest, FILE_MODE_READ, &stream);
    if (!status) {
        status = file_read(&stream, MANIFEST_LIMIT, true, &bytes);
        int closed = file_close(&stream);
        if (!status) status = closed;
    }
    size_t position;
    Value decoded = {0};
    const char *data = bytes.count ? (const char *)bytes.data : "";
    size_t bom = bytes.count >= 3 && memcmp(data, "\xef\xbb\xbf", 3) == 0 ? 3 : 0;
    const char *failure = status == EFBIG ? "UI project manifest exceeds its size limit" :
        status ? "cannot read UI project manifest" :
        json_parse(context.heap, (Text){data + bom, bytes.count - bom}, context.frame, context.site, &decoded, &position);
    if (failure && !status) {
        char location[48];
        snprintf(location, sizeof location, " byte %zu", bom + position + 1);
        string_builder_append(context.detail, path_basename(manifest));
        string_builder_append(context.detail, text_from_cstr(location));
    }
    if (!failure) *settings = decoded;
    free(bytes.data);
    return failure;
}

// The editor still uses the version-1 settings view. Only authoring fields are
// copied into/out of ui; name, id and the publishing version live at the root.
HeapStatus ui_workspace_copy_authoring(Heap *heap, Value from, Value to)
{
    size_t count = 0;
    HeapStatus status = heap_count(heap, from, &count);
    for (size_t i = 0; !status && i < count; ++i) {
        HeapEntry entry;
        status = heap_entry(heap, from, i, &entry);
        if (status) break;
        Text key = string_field(entry.key);
        if (text_equal(key, text_from_cstr("name")) || text_equal(key, text_from_cstr("id")) ||
            text_equal(key, text_from_cstr("version"))) continue;
        status = heap_dict_set(heap, to, entry.key, entry.value, TYPE_ANY);
    }
    return status;
}

static const char *workspace_publish_error(UiWorkspaceContext context, const char *manifest,
                                           const Diagnostic *diagnostic)
{
    string_builder_append(context.detail, text_from_cstr(manifest));
    string_builder_append(context.detail, text_from_cstr(": "));
    string_builder_append(context.detail, text_from_cstr(diagnostic->message));
    return "invalid project manifest";
}

const char *ui_workspace_open(UiWorkspaceContext context, Text path, Value *result)
{
    char *normalized = NULL, *root = NULL, *manifest = NULL, *blueprint = NULL, *requested_root = NULL;
    const char *failure = path_normalize(path, &normalized);
    bool exists = true;
    if (!failure) {
        Text name = path_basename(normalized);
        if (!project_manifest_canonical(normalized) && !workspace_suffix(name, ".uiproject"))
            requested_root = path_real(normalized, true);
        if (requested_root) {
            root = path_combine("", text_from_cstr(requested_root));
        } else if (ui_blueprint_path(text_from_cstr(normalized))) {
            blueprint = path_real(normalized, false);
            root = blueprint ? path_directory(blueprint) : NULL;
            if (!root) failure = "cannot resolve selected UI blueprint";
        } else {
            failure = manifest_destination(normalized, &root, &manifest);
        }
    }
    if (!failure && !root) failure = "cannot resolve project directory";
    if (!failure && !manifest) {
        int found = project_manifest_find(root, &manifest);
        if (!found) {
            free(root);
            root = path_directory(manifest);
            if (!root) failure = "cannot resolve project directory";
        } else if (found != ENOENT) {
            if (manifest) string_builder_append(context.detail, text_from_cstr(manifest));
            failure = "cannot read a regular blit.project manifest";
        }
        while (!failure && !manifest) {
            failure = ui_workspace_find_legacy(root, &manifest);
            if (failure || manifest) break;
            char *parent = path_directory(root);
            if (!parent || strlen(parent) >= strlen(root)) {
                free(parent);
                if (blueprint) failure = "no blit.project or legacy .uiproject found for selected blueprint";
                break;
            }
            free(root);
            root = parent;
        }
        if (!failure && !manifest) {
            free(root);
            root = path_combine("", text_from_cstr(requested_root));
            exists = false;
            manifest = root ? path_combine(root, text_from_cstr(BLIT_PROJECT_FILE)) : NULL;
            if (!manifest) failure = "cannot allocate project manifest path";
        }
    }

    Text selected = {0};
    if (!failure && blueprint && path_contains(root, blueprint)) {
        size_t length = strlen(root);
        selected = text_from_cstr(blueprint + length + (root[length - 1] != '/'));
        if (!ui_blueprint_path(selected) || !archive_path_valid(selected)) failure = "invalid selected blueprint path";
    } else if (!failure && blueprint) failure = "selected blueprint lies outside the project";
    Value settings = {0}, project = {0};
    Heap *heap = context.heap;
    HeapStatus status = HEAP_OK;
    bool canonical = !failure && project_manifest_canonical(manifest);
    if (!failure && exists && canonical) {
        FileInfo info;
        PublishManifest publish = {0};
        Diagnostic diagnostic = {0};
        int check = file_info_nofollow(manifest, &info);
        if (check || info.kind != FILE_REGULAR) failure = "cannot resolve blit.project as a regular file";
        else if (!publish_manifest_load(&publish, manifest, path_basename(root), false, &diagnostic))
            failure = workspace_publish_error(context, manifest, &diagnostic);
        Value document = {0};
        size_t position = 0;
        if (!failure) failure = json_parse(heap, (Text){publish.source.data, publish.source.length}, context.frame,
                                          context.site, &document, &position);
        Value ui = field(heap, document, "ui");
        if (!failure && ui.kind != VALUE_NIL)
            failure = ui_workspace_validate_settings(heap, ui, false, context.detail);
        if (!failure) {
            if (ui.kind == VALUE_NIL) status = make_dict(context, &settings);
            else status = heap_dict_remove(heap, document, value_string(text_from_cstr("ui")), context.frame, &settings);
            if (!status && ui.kind != VALUE_NIL) {
                const char *identity[] = {"name", "id", "version"};
                for (size_t i = 0; !status && i < sizeof identity / sizeof *identity; ++i) {
                    Value dropped = {0};
                    status = heap_dict_remove(heap, settings, value_string(text_from_cstr(identity[i])), context.frame, &dropped);
                    if (!status && value_is_managed(dropped)) heap_free(heap, dropped);
                    else value_release(dropped);
                }
            }
            if (!status) status = put_text(heap, settings, "name", publish.name);
            if (!status) status = put_text(heap, settings, "id", publish.id);
            if (!status) status = put(heap, settings, "version", value_integer(1));
        }
        if (value_is_managed(document)) heap_free(heap, document);
        publish_manifest_destroy(&publish);
    } else if (!failure && exists) {
        char *file = file_project_asset_path(root, path_basename(manifest));
        failure = file ? ui_workspace_read(context, file, &settings) : "cannot resolve UI project manifest";
        if (!failure) failure = ui_workspace_validate_settings(heap, settings, true, context.detail);
        free(file);
    } else if (!failure) {
        status = make_dict(context, &settings);
        if (status == HEAP_OK) status = put(heap, settings, "version", value_integer(1));
        if (status == HEAP_OK) status = put_text(heap, settings, "name", path_basename(root));
    }
    if (!failure && status == HEAP_OK) status = make_dict(context, &project);
    if (!failure && status == HEAP_OK) status = put_text(heap, project, "root", text_from_cstr(root));
    if (!failure && status == HEAP_OK) status = put_text(heap, project, "manifest", text_from_cstr(manifest));
    if (!failure && status == HEAP_OK) status = put(heap, project, "exists", value_bool(exists));
    if (!failure && status == HEAP_OK && requested_root)
        status = put_text(heap, project, "directory", text_from_cstr(requested_root));
    if (!failure && status == HEAP_OK) status = put(heap, project, "canonical", value_bool(canonical));
    if (!failure && status == HEAP_OK && selected.length) status = put_text(heap, project, "selected", selected);
    if (!failure && status == HEAP_OK) status = put(heap, project, "settings", settings);
    if (!failure && status != HEAP_OK) failure = heap_status_message(status);
    if (failure) {
        if (value_is_managed(settings)) heap_free(heap, settings);
        else value_release(settings);
        if (value_is_managed(project)) heap_free(heap, project);
    } else *result = project;
    free(blueprint);
    free(manifest);
    free(root);
    free(normalized);
    free(requested_root);
    return failure;
}

const char *ui_workspace_save(UiWorkspaceContext context, Text path, Value settings)
{
    Heap *heap = context.heap;
    const char *failure = ui_workspace_validate_settings(heap, settings, true, context.detail);
    char *normalized = NULL, *root = NULL, *manifest = NULL;
    Value encoded = {0};
    if (!failure) failure = path_normalize(path, &normalized);
    if (!failure) failure = manifest_destination(normalized, &root, &manifest);
    bool canonical = !failure && project_manifest_canonical(manifest);
    Value document = canonical ? (Value){0} : settings;
    FileInfo info;
    int existing = failure ? ENOENT : file_info_nofollow(manifest, &info);
    if (!failure && existing != ENOENT && (existing || info.kind != FILE_REGULAR))
        failure = "manifest must be a regular file";
    if (!failure && canonical) {
        HeapStatus status = HEAP_OK;
        if (existing == ENOENT) {
            status = make_dict(context, &document);
            if (!status) status = put(heap, document, "name", field(heap, settings, "name"));
            Value id = field(heap, settings, "id");
            if (!status && id.kind != VALUE_NIL) status = put(heap, document, "id", id);
        } else failure = ui_workspace_read(context, manifest, &document);
        if (!failure && document.kind != VALUE_DICT) failure = "expected a project manifest object";
        if (!failure && !status) {
            Value ui = field(heap, document, "ui");
            if (ui.kind == VALUE_NIL) {
                status = make_dict(context, &ui);
                if (!status) status = put(heap, document, "ui", ui);
            } else failure = ui_workspace_validate_settings(heap, ui, false, context.detail);
            if (!failure && !status) status = ui_workspace_copy_authoring(heap, settings, ui);
        }
        if (!failure && status) failure = heap_status_message(status);
    }
    if (!failure) failure = json_encode_pretty(heap, document, MANIFEST_LIMIT, &encoded);
    if (!failure) {
        Text text = value_string_text(encoded);
        if (canonical) {
            PublishManifest validation = {0};
            Diagnostic diagnostic = {0};
            FileBytes bytes = {.data = malloc(text.length), .count = text.length};
            if (!bytes.data) failure = "cannot allocate project manifest";
            else {
                memcpy(bytes.data, text.data, text.length);
                if (!publish_manifest_decode(&validation, manifest, bytes, false, path_basename(root), &diagnostic))
                    failure = workspace_publish_error(context, manifest, &diagnostic);
            }
            publish_manifest_destroy(&validation);
        }
        if (!failure) {
            int status;
            if (existing == ENOENT && canonical) {
                StagedFile stage = {0};
                status = file_stage(manifest, &stage);
                if (!status) status = file_write(&stage.file, (const uint8_t *)text.data, text.length);
                if (!status) status = file_commit_new(&stage, manifest);
                file_discard(&stage);
            } else status = file_replace_bytes(manifest, (const uint8_t *)text.data, text.length);
            if (status) failure = strerror(status);
        }
    }
    value_release(encoded);
    if (canonical && value_is_managed(document)) heap_free(heap, document);
    free(manifest);
    free(root);
    free(normalized);
    return failure;
}

typedef struct {
    char *path;
    uint64_t hash;
} WorkspacePath;

typedef struct {
    WorkspacePath *slots;
    size_t count, capacity;
} WorkspacePaths;

typedef struct {
    UiWorkspaceContext context;
    const char *root;
    Value settings, issues;
    WorkspacePaths visited;
    FileNames files; // Borrows paths from visited.
    Text *component_locations; // Borrows strings from settings.
    size_t component_location_count;
    bool all_components, default_components;
} WorkspaceScan;

static uint64_t workspace_path_hash(Text path)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < path.length; ++i) {
        hash ^= (unsigned char)path.data[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static WorkspacePath *workspace_path_slot(WorkspacePath *slots, size_t capacity, const char *path, uint64_t hash)
{
    size_t mask = capacity - 1;
    size_t index = (size_t)hash & mask;
    while (slots[index].path && (slots[index].hash != hash || strcmp(slots[index].path, path) != 0)) {
        index = (index + 1) & mask;
    }
    return &slots[index];
}

static HeapStatus visit_workspace_path(WorkspacePaths *paths, char *path, bool *added)
{
    *added = false;
    uint64_t hash = workspace_path_hash(text_from_cstr(path));
    WorkspacePath *slot = NULL;
    if (paths->capacity) {
        slot = workspace_path_slot(paths->slots, paths->capacity, path, hash);
        if (slot->path) return HEAP_OK;
    }
    if (paths->count >= WORKSPACE_ENTRY_LIMIT) return HEAP_TOO_LARGE;
    // Grow near 80% occupancy to fit the workspace limit in 131,072 slots.
    if (paths->count >= paths->capacity - paths->capacity / 5) {
        size_t capacity = paths->capacity ? paths->capacity * 2 : 16;
        WorkspacePath *slots = calloc(capacity, sizeof *slots);
        if (!slots) return HEAP_NO_MEMORY;
        for (size_t i = 0; i < paths->capacity; ++i) {
            WorkspacePath entry = paths->slots[i];
            if (entry.path) *workspace_path_slot(slots, capacity, entry.path, entry.hash) = entry;
        }
        free(paths->slots);
        paths->slots = slots;
        paths->capacity = capacity;
        slot = workspace_path_slot(slots, capacity, path, hash);
    }
    *slot = (WorkspacePath){.path = path, .hash = hash};
    ++paths->count;
    *added = true;
    return HEAP_OK;
}

static void destroy_workspace_scan(WorkspaceScan *scan)
{
    free(scan->component_locations);
    free(scan->files.data);
    for (size_t i = 0; i < scan->visited.capacity; ++i) free(scan->visited.slots[i].path);
    free(scan->visited.slots);
}

static const char *asset_kind(Text path)
{
    static const char *const images[] = {".png", ".jpg", ".jpeg", ".bmp", ".webp"};
    static const char *const fonts[] = {".ttf", ".otf", ".ttc", ".otc", ".woff", ".woff2", ".pcf", ".bdf", ".fon", ".fnt", ".texturefont"};
    if (ui_blueprint_path(path)) return "blueprint";
    if (ui_theme_path(path)) return "theme";
    if (blit_defs_path(path)) return "definitions";
    for (size_t i = 0; i < sizeof images / sizeof *images; ++i) {
        if (workspace_suffix(path, images[i])) return "image";
    }
    for (size_t i = 0; i < sizeof fonts / sizeof *fonts; ++i) {
        if (workspace_suffix(path, fonts[i])) return "font";
    }
    return NULL;
}

static HeapStatus add_issue(WorkspaceScan *scan, Text path, Text related, const char *message)
{
    if (scan->issues.kind != VALUE_ARRAY) return HEAP_OK;
    Heap *heap = scan->context.heap;
    Value issue = {0};
    HeapStatus status = make_dict(scan->context, &issue);
    if (status == HEAP_OK) status = put_text(heap, issue, "path", path);
    if (status == HEAP_OK && related.length) status = put_text(heap, issue, "related", related);
    if (status == HEAP_OK) status = put_text(heap, issue, "message", text_from_cstr(message));
    if (status == HEAP_OK) status = put(heap, scan->issues, NULL, issue);
    if (status != HEAP_OK && value_is_managed(issue)) heap_free(heap, issue);
    return status;
}

static HeapStatus scan_location(WorkspaceScan *scan, Text location)
{
    FileNames pending = {0};
    char *entry = path_combine("", location);
    if (!entry || !VECTOR_PUSH(&pending, entry)) {
        free(entry);
        return HEAP_NO_MEMORY;
    }
    HeapStatus status = HEAP_OK;
    while (!status && pending.count) {
        entry = pending.data[--pending.count];
        bool added;
        status = visit_workspace_path(&scan->visited, entry, &added);
        if (!added) {
            free(entry);
            continue;
        }
        Text relative = text_from_cstr(entry);
        bool root = text_equal(relative, text_from_cstr("."));
        char *file = path_combine(scan->root, root ? (Text){0} : relative);
        if (!file) {
            status = HEAP_NO_MEMORY;
            break;
        }
        FileInfo info;
        int code = file_info_nofollow(file, &info);
        char *actual = !code && (info.kind == FILE_DIRECTORY || info.kind == FILE_REGULAR) ?
                       path_real(file, info.kind == FILE_DIRECTORY) : NULL;
        if (!actual || strcmp(actual, file) != 0) {
            // Links discovered during traversal never enter the workspace index.
            if (!actual && !code && info.kind == FILE_OTHER && !text_equal(relative, location)) {
                free(file);
                continue;
            }
            status = add_issue(scan, relative, (Text){0}, "cannot resolve project location as a local file or directory");
        } else if (info.kind == FILE_REGULAR) {
            if (asset_kind(relative) && !VECTOR_PUSH(&scan->files, entry)) status = HEAP_NO_MEMORY;
        } else {
            FileNames names = {0};
            code = file_list(actual, &names);
            if (code) status = add_issue(scan, relative, (Text){0}, strerror(code));
            for (size_t i = 0; !status && i < names.count; ++i) {
                if (names.data[i][0] == '.') continue;
                char *child = path_combine(root ? "" : entry, text_from_cstr(names.data[i]));
                if (!child) status = HEAP_NO_MEMORY;
                else if (archive_path_valid(text_from_cstr(child))) {
                    if (pending.count >= WORKSPACE_ENTRY_LIMIT) status = HEAP_TOO_LARGE;
                    else if (!VECTOR_PUSH(&pending, child)) status = HEAP_NO_MEMORY;
                    else child = NULL;
                }
                free(child);
            }
            file_names_destroy(&names);
        }
        free(actual);
        free(file);
    }
    file_names_destroy(&pending);
    return status;
}

static int order_files(const void *left, const void *right)
{
    return strcmp(*(char *const *)left, *(char *const *)right);
}

static HeapStatus scan_associations(WorkspaceScan *scan)
{
    Heap *heap = scan->context.heap;
    Value associations = field(heap, scan->settings, "resources");
    if (associations.kind != VALUE_DICT) return HEAP_OK;
    uint32_t iterator;
    HeapStatus status = heap_iterator_open(heap, associations, &iterator);
    if (status) return status;
    for (;;) {
        bool available;
        Value key, entry;
        status = heap_iterator_next(heap, iterator, &available, &key, &entry);
        if (status || !available) break;
        Text path = string_field(entry);
        char *file = file_project_asset_path(scan->root, path);
        status = file ? scan_location(scan, path) : add_issue(scan, path, string_field(key), "missing associated resource");
        free(file);
        if (status) break;
    }
    heap_iterator_close(heap, iterator);
    return status;
}

static const char *scan_project(WorkspaceScan *scan, Value project, char **root)
{
    Heap *heap = scan->context.heap;
    Text input = string_field(field(heap, project, "root"));
    if (!input.length || memchr(input.data, '\0', input.length)) return "expected an open UI project";
    char *path = path_combine("", input);
    *root = path ? path_real(path, true) : NULL;
    free(path);
    if (!*root) return "cannot resolve UI project directory";
    scan->root = *root;
    scan->settings = field(heap, project, "settings");
    Value canonical = field(heap, project, "canonical");
    scan->default_components = canonical.kind == VALUE_BOOL && canonical.as.boolean &&
                               field(heap, scan->settings, "components").kind == VALUE_NIL;
    const char *failure = ui_workspace_validate_settings(heap, scan->settings, true, scan->context.detail);
    if (failure) return failure;
    HeapStatus status = HEAP_OK;
    for (size_t i = 0; !status && i < sizeof locations / sizeof *locations; ++i) {
        Value paths = field(heap, scan->settings, locations[i]);
        if (paths.kind == VALUE_NIL) {
            if (i == 0) status = scan_location(scan, text_from_cstr("."));
            continue;
        }
        size_t count = 0;
        status = heap_count(heap, paths, &count);
        for (size_t j = 0; !status && j < count; ++j) {
            Value entry;
            status = heap_array_get(heap, paths, j, &entry);
            if (!status) status = scan_location(scan, string_field(entry));
        }
    }
    if (!status) status = scan_associations(scan);
    if (!status && scan->files.count > 1)
        qsort(scan->files.data, scan->files.count, sizeof *scan->files.data, order_files);
    return status ? heap_status_message(status) : NULL;
}

const char *ui_workspace_definition_files(const char *root, FileNames *files)
{
    Heap heap = {0};
    StringBuilder detail = {0};
    UiWorkspaceContext context = {.heap = &heap, .detail = &detail};
    WorkspaceScan scan = {.context = context};
    Value project;
    const char *failure = ui_workspace_open(context, text_from_cstr(root), &project);
    char *resolved = NULL;
    if (!failure) {
        char *expected = path_real(root, true);
        Text actual = string_field(field(&heap, project, "root"));
        if (expected && text_equal(actual, text_from_cstr(expected))) {
            failure = scan_project(&scan, project, &resolved);
        } else {
            scan.root = expected ? expected : root;
            HeapStatus status = scan_location(&scan, text_from_cstr("."));
            if (status != HEAP_OK) failure = heap_status_message(status);
        }
        free(expected);
    }
    if (!failure) {
        for (size_t i = 0; i < scan.files.count; ++i) {
            Text path = text_from_cstr(scan.files.data[i]);
            if (!blit_defs_path(path)) continue;
            char *copy = path_combine("", path);
            if (!copy || !VECTOR_PUSH(files, copy)) {
                free(copy);
                failure = "out of memory locating shared definitions";
                break;
            }
        }
    }
    if (failure) file_names_destroy(files);
    destroy_workspace_scan(&scan);
    free(resolved);
    heap_destroy(&heap);
    string_builder_destroy(&detail);
    return failure;
}

static int order_locations(const void *left, const void *right)
{
    const Text *a = left, *b = right;
    size_t shared = a->length < b->length ? a->length : b->length;
    int order = memcmp(a->data, b->data, shared);
    if (order) return order;
    return (a->length > b->length) - (a->length < b->length);
}

static HeapStatus index_component_locations(WorkspaceScan *scan)
{
    Heap *heap = scan->context.heap;
    Value paths = field(heap, scan->settings, "components");
    if (paths.kind == VALUE_NIL) return HEAP_OK;
    size_t count;
    HeapStatus status = heap_count(heap, paths, &count);
    if (status || !count) return status;
    Text *entries = malloc(count * sizeof *entries);
    if (!entries) return HEAP_NO_MEMORY;
    scan->component_locations = entries;
    for (size_t i = 0; i < count; ++i) {
        Value entry;
        status = heap_array_get(heap, paths, i, &entry);
        if (status) return status;
        Text path = string_field(entry);
        if (text_equal(path, text_from_cstr("."))) {
            scan->all_components = true;
            return HEAP_OK;
        }
        entries[i] = path;
    }
    qsort(entries, count, sizeof *entries, order_locations);
    scan->component_location_count = count;
    return HEAP_OK;
}

static bool is_component(const WorkspaceScan *scan, Text file)
{
    if (scan->all_components) return true;
    if (scan->default_components) {
        for (size_t start = 0; start < file.length;) {
            const char *slash = memchr(file.data + start, '/', file.length - start);
            if (!slash) break;
            if (text_equal((Text){file.data + start, (size_t)(slash - (file.data + start))}, text_from_cstr("components")))
                return true;
            start = (size_t)(slash - file.data) + 1;
        }
    }
    size_t count = scan->component_location_count;
    if (!count) return false;
    const Text *entries = scan->component_locations;
    // A declaration matches a complete path or an ancestor directory.
    for (size_t i = 0; i < file.length; ++i) {
        if (file.data[i] != '/') continue;
        Text parent = {file.data, i};
        if (bsearch(&parent, entries, count, sizeof *entries, order_locations)) return true;
    }
    return bsearch(&file, entries, count, sizeof *entries, order_locations) != NULL;
}

static HeapStatus add_blueprint_paths(WorkspaceScan *scan, Value asset, Text path, bool resources,
                                      const UiBlueprint *definition)
{
    Heap *heap = scan->context.heap;
    Value paths = {0};
    uint32_t count = resources ? definition->resource_count : definition->component_count;
    // Both tables have already been decoded with bounds-checked string indices.
    bool *seen = count ? calloc(definition->string_count, sizeof *seen) : NULL;
    if (count && !seen) return HEAP_NO_MEMORY;
    HeapStatus status = make_array(scan->context, &paths);
    for (uint32_t i = 0; !status && i < count; i = resources ? i + 1 : ui_blueprint_next_component(definition, i)) {
        uint32_t index = resources ? definition->resources[i].path : definition->components[i].path;
        if (seen[index]) continue;
        seen[index] = true;
        Text related = definition->strings[index];
        status = put_text(heap, paths, NULL, related);
        if (!status) {
            char *file = file_project_asset_path(scan->root, related);
            if (!file) status = add_issue(scan, path, related,
                resources ? "missing blueprint resource" : "missing linked blueprint");
            free(file);
        }
    }
    if (!status) status = put(heap, asset, resources ? "resources" : "components", paths);
    if (status && value_is_managed(paths)) heap_free(heap, paths);
    free(seen);
    return status;
}

typedef struct {
    WorkspaceScan *scan;
    Text path;
    Value resources;
    HeapStatus status;
} ThemeCatalogEntry;

static const char *catalog_theme_resource(void *context, Text path)
{
    ThemeCatalogEntry *entry = context;
    Heap *heap = entry->scan->context.heap;
    HeapStatus status = put_text(heap, entry->resources, NULL, path);
    if (!status) {
        char *file = file_project_asset_path(entry->scan->root, path);
        if (!file) status = add_issue(entry->scan, entry->path, path, "missing theme resource");
        free(file);
    }
    entry->status = status;
    return status ? heap_status_message(status) : NULL;
}

static HeapStatus add_theme_paths(WorkspaceScan *scan, Value asset, Text path)
{
    Heap *heap = scan->context.heap;
    FileBytes bytes = {0};
    UiThemeDefinition definition = {0};
    const char *error = ui_theme_read_project(scan->root, path, &bytes, &definition);
    HeapStatus status = HEAP_OK;
    if (error) status = add_issue(scan, path, (Text){0}, error);
    else {
        ThemeCatalogEntry entry = {.scan = scan, .path = path};
        status = make_array(scan->context, &entry.resources);
        if (!status) {
            error = ui_theme_visit_assets(&definition, catalog_theme_resource, &entry);
            status = error ? (entry.status ? entry.status : HEAP_NO_MEMORY) : put(heap, asset, "resources", entry.resources);
        }
        if (status && value_is_managed(entry.resources)) heap_free(heap, entry.resources);
    }
    arena_destroy(&definition.arena);
    free(bytes.data);
    return status;
}

static HeapStatus add_asset_record(WorkspaceScan *scan, Value assets, const char *file)
{
    Heap *heap = scan->context.heap;
    Value asset = {0};
    Text path = text_from_cstr(file);
    const char *kind = ui_blueprint_path(path) && is_component(scan, path) ? "component" : asset_kind(path);
    HeapStatus status = make_dict(scan->context, &asset);
    if (!status) status = put_text(heap, asset, "path", path);
    if (!status) status = put_text(heap, asset, "kind", text_from_cstr(kind));
    if (!status && ui_blueprint_path(path)) {
        UiBlueprint definition = {0};
        const char *failure = ui_blueprint_read_project(scan->root, path, &definition);
        if (failure) status = add_issue(scan, path, (Text){0}, failure);
        else {
            UiKind root_kind = definition.nodes[0].kind;
            Value control = {.kind = VALUE_ENUM, .as.enumeration = {TYPE_UI_CONTROL, root_kind}};
            status = put(heap, asset, "root_control", control);
            if (!status) status = put(heap, asset, "root_floating", value_bool(ui_control_has(root_kind, UI_CONTROL_FLOATING)));
            const UiBlueprintNode *root = &definition.nodes[0];
            for (uint32_t i = 0; i < root->property_count && !status; ++i) {
                const UiBlueprintProperty *property = &definition.properties[root->first_property + i];
                if (property->id == UI_PROP_NAME) {
                    status = put_text(heap, asset, "root_name", definition.strings[property->as.index]);
                    break;
                }
            }
            if (!status) {
                Value properties;
                const char *error = ui_blueprint_root_properties(heap, scan->context.frame, scan->context.site, &definition, &properties);
                if (error) status = add_issue(scan, path, (Text){0}, error);
                else status = put(heap, asset, "root_properties", properties);
            }
            if (!status) status = add_blueprint_paths(scan, asset, path, false, &definition);
            if (!status) status = add_blueprint_paths(scan, asset, path, true, &definition);
            const FileBytes *bytes = ui_blueprint_metadata(&definition, 0, UI_BLUEPRINT_CONTRACT);
            if (!status && bytes) {
                Value contract;
                const char *error = ui_contract_decode(bytes, heap, scan->context.frame, scan->context.site, &contract);
                if (error) status = add_issue(scan, path, (Text){0}, error);
                else status = put(heap, asset, "contract", contract);
            }
        }
        ui_blueprint_destroy(&definition);
    } else if (!status && ui_theme_path(path)) {
        status = add_theme_paths(scan, asset, path);
    } else if (!status && blit_defs_path(path)) {
        Value resource;
        const char *error = blit_defs_read(scan->root, path, heap, scan->context.frame, scan->context.site, &resource);
        if (error) status = add_issue(scan, path, (Text){0}, error);
        else status = put(heap, asset, "definitions", resource);
    }
    if (!status) status = put(heap, assets, NULL, asset);
    if (status && value_is_managed(asset)) heap_free(heap, asset);
    return status;
}

const char *ui_workspace_assets(UiWorkspaceContext context, Value project, Value *result)
{
    WorkspaceScan scan = {.context = context};
    char *root = NULL;
    Value catalog = {0}, assets = {0};
    Heap *heap = context.heap;
    HeapStatus status = make_array(context, &scan.issues);
    const char *failure = status ? heap_status_message(status) : scan_project(&scan, project, &root);
    if (!failure) {
        status = index_component_locations(&scan);
        if (!status) status = make_dict(context, &catalog);
        if (!status) status = put(heap, catalog, "issues", scan.issues);
        if (!status) status = make_array(context, &assets);
        if (!status) status = put(heap, catalog, "assets", assets);
        for (size_t i = 0; !status && i < scan.files.count; ++i)
            status = add_asset_record(&scan, assets, scan.files.data[i]);
        Value identities = {.kind = VALUE_NIL};
        if (!status) status = make_dict(context, &identities);
        size_t count = 0;
        if (!status) status = heap_count(heap, assets, &count);
        for (size_t i = 0; !status && i < count; ++i) {
            Value asset;
            status = heap_array_get(heap, assets, i, &asset);
            Value definitions = field(heap, asset, "definitions");
            if (status || definitions.kind != VALUE_DICT) continue;
            Value id = field(heap, definitions, "id"), previous;
            Value path = field(heap, asset, "path");
            status = heap_dict_get(heap, identities, id, &previous);
            if (!status && value_type(previous) == TYPE_STRING)
                status = add_issue(&scan, value_string_text(path), value_string_text(previous), "duplicate shared definition resource identity");
            else if (!status) status = heap_dict_set(heap, identities, id, path, TYPE_ANY);
        }
        if (identities.kind == VALUE_DICT) heap_free(heap, identities);
        if (status) failure = heap_status_message(status);
    }
    if (failure) {
        if (value_is_managed(assets)) heap_free(heap, assets);
        if (value_is_managed(scan.issues)) heap_free(heap, scan.issues);
        if (value_is_managed(catalog)) heap_free(heap, catalog);
    } else *result = catalog;
    destroy_workspace_scan(&scan);
    free(root);
    return failure;
}

typedef struct {
    char *destination;
    StagedFile staged;
    char before[UI_ASSET_REVISION_SIZE], after[UI_ASSET_REVISION_SIZE];
} RebuiltAsset;

typedef struct {
    const char *root;
    Heap index;
    Value files;
    RebuiltAsset *assets;
    UiAssets validation;
    UiBlueprintInstanceContext instance;
    char *issue;
    bool revisions;
} Rebuild;

static const char *read_rebuilt(void *context, Text path, UiBlueprint *definition)
{
    Rebuild *rebuild = context;
    Value index;
    HeapStatus status = heap_dict_get(&rebuild->index, rebuild->files, value_string(path), &index);
    if (status) return heap_status_message(status);
    if (index.kind != VALUE_INT) return ui_blueprint_read_project(rebuild->root, path, definition);
    FileBytes bytes = {0};
    const char *failure = ui_blueprint_read_file(rebuild->assets[index.as.integer].staged.name, &bytes);
    if (!failure) failure = ui_blueprint_decode(&bytes, definition);
    free(bytes.data);
    return failure;
}

static const char *stage_rebuild(Rebuild *rebuild, Text path, size_t index, StringBuilder *detail)
{
    RebuiltAsset *asset = &rebuild->assets[index];
    asset->destination = file_project_asset_path(rebuild->root, path);
    if (!asset->destination) return "cannot resolve dependent blueprint";
    FileBytes original = {0}, compiled = {0};
    const char *failure = ui_blueprint_read_file(asset->destination, &original);
    if (!failure) failure = ui_blueprint_recompile(rebuild->root, path, &original, read_rebuilt, rebuild, &compiled, detail);
    bool changed = !failure && (original.count != compiled.count || memcmp(original.data, compiled.data, original.count) != 0);
    if (changed && rebuild->validation.vfs) {
        failure = ui_blueprint_author_instance(rebuild->validation, rebuild->instance, path, &compiled, false, NULL, rebuild->issue);
    }
    if (changed && !failure) {
        ui_asset_revision_bytes(&original, asset->before);
        if (rebuild->revisions) ui_asset_revision_bytes(&compiled, asset->after);
        int code = file_stage(asset->destination, &asset->staged);
        if (!code) {
            code = file_write(&asset->staged.file, compiled.data, compiled.count);
            int closed = file_close(&asset->staged.file);
            if (!code) code = closed;
        }
        if (code) failure = strerror(code);
        else {
            HeapStatus status = heap_dict_set(&rebuild->index, rebuild->files, value_string(path),
                                              value_integer((int64_t)index), TYPE_INT);
            if (status) failure = heap_status_message(status);
        }
    }
    free(compiled.data);
    free(original.data);
    return failure;
}

static HeapStatus add_rebuild_result(UiWorkspaceContext context, Value updated, Text path, const RebuiltAsset *asset)
{
    Heap *heap = context.heap;
    Value record = {0};
    HeapStatus status = make_dict(context, &record);
    if (!status) status = put_text(heap, record, "path", path);
    if (!status) status = put_text(heap, record, "before", text_from_cstr(asset->before));
    if (!status) status = put_text(heap, record, "after", text_from_cstr(asset->after));
    if (!status) status = put(heap, updated, NULL, record);
    if (status && value_is_managed(record)) heap_free(heap, record);
    return status;
}

const char *ui_workspace_rebuild(UiWorkspaceContext context, Value project, Text changed, bool revisions,
                                 const UiAssets *validation_assets, Value *result, char issue[UI_BLUEPRINT_ERROR_BYTES])
{
    WorkspaceScan scan = {.context = context};
    char *root = NULL;
    FileNames ordered = {0};
    const char *failure = scan_project(&scan, project, &root);
    if (!failure) failure = ui_blueprint_dependents(root, &scan.files, changed, &ordered, context.detail);
    Vfs workspace = {0};
    Rebuild rebuild = {.root = root, .revisions = revisions, .issue = issue,
                       .instance = {context.heap, context.frame, context.site}};
    if (!failure && validation_assets && ordered.count) {
        failure = vfs_init(&workspace, root);
        rebuild.validation = *validation_assets;
        rebuild.validation.vfs = &workspace;
    }
    if (!failure) {
        rebuild.assets = ordered.count ? calloc(ordered.count, sizeof *rebuild.assets) : NULL;
        if (ordered.count && !rebuild.assets) failure = "out of memory staging UI blueprint rebuild";
    }
    if (!failure) {
        HeapStatus status = heap_make_dict(&rebuild.index, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &rebuild.files);
        if (status) failure = heap_status_message(status);
    }
    Text failed_path = {0};
    Value updated = {0};
    if (!failure) {
        HeapStatus status = make_array(context, &updated);
        if (status) failure = heap_status_message(status);
    }
    for (size_t i = 0; !failure && i < ordered.count; ++i) {
        Text path = text_from_cstr(ordered.data[i]);
        StringBuilder reason = {0};
        failure = stage_rebuild(&rebuild, path, i, &reason);
        if (failure && reason.string) {
            string_builder_append(context.detail, path);
            string_builder_append(context.detail, text_from_cstr(" -> "));
            string_builder_append(context.detail, string_text(reason.string));
        }
        string_builder_destroy(&reason);
        if (!failure && rebuild.assets[i].staged.name) {
            HeapStatus status = revisions ? add_rebuild_result(context, updated, path, &rebuild.assets[i]) :
                                            put_text(context.heap, updated, NULL, path);
            if (status) failure = heap_status_message(status);
        }
        if (failure) failed_path = path;
    }
    for (size_t i = 0; !failure && i < ordered.count; ++i) {
        RebuiltAsset *asset = &rebuild.assets[i];
        if (!asset->staged.name) continue;
        Text path = text_from_cstr(ordered.data[i]);
        char observed[UI_ASSET_REVISION_SIZE];
        failure = ui_asset_revision(root, path, observed);
        if (!failure && strcmp(observed, asset->before) != 0) failure = "dependent blueprint changed during rebuild";
        if (failure) failed_path = path;
    }
    for (size_t i = 0; !failure && i < ordered.count; ++i) {
        RebuiltAsset *asset = &rebuild.assets[i];
        if (!asset->staged.name) continue;
        int code = file_commit(&asset->staged, asset->destination);
        if (code) {
            failure = strerror(code);
            failed_path = text_from_cstr(ordered.data[i]);
        }
    }
    if (failure) {
        if (failed_path.length && !context.detail->string) string_builder_append(context.detail, failed_path);
        if (value_is_managed(updated)) heap_free(context.heap, updated);
    } else *result = updated;
    for (size_t i = 0; rebuild.assets && i < ordered.count; ++i) {
        file_discard(&rebuild.assets[i].staged);
        free(rebuild.assets[i].destination);
    }
    heap_destroy(&rebuild.index);
    free(rebuild.assets);
    file_names_destroy(&ordered);
    destroy_workspace_scan(&scan);
    vfs_destroy(&workspace);
    free(root);
    return failure;
}
