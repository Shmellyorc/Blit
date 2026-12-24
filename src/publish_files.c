#include "texture_font_asset.h"
#include "publish_files.h"
#include "archive.h"
#include "blit_defs.h"
#include "ui_contract.h"
#include "paths.h"
#include "ui_blueprint_project.h"
#include "ui_blueprint_runtime.h"
#include "ui_theme_asset.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { PATH_DEPTH_LIMIT = 64 };

static Text next_part(Text *path)
{
    const char *slash = memchr(path->data, '/', path->length);
    size_t length = slash ? (size_t)(slash - path->data) : path->length;
    Text part = {path->data, length};
    size_t advance = length + (slash != NULL);
    path->data += advance;
    path->length -= advance;
    return part;
}

static bool segment_match(Text pattern, Text name)
{
    size_t at = 0, p = 0, star = SIZE_MAX, retry = 0;
    while (at < name.length) {
        if (p < pattern.length && pattern.data[p] == '*') {
            star = p++;
            retry = at;
        } else if (p < pattern.length && pattern.data[p] == '?') {
            at += utf8_width(name.data + at, name.length - at);
            ++p;
        } else if (p < pattern.length && pattern.data[p] == name.data[at]) {
            ++at;
            ++p;
        } else if (star != SIZE_MAX) {
            retry += utf8_width(name.data + retry, name.length - retry);
            at = retry;
            p = star + 1;
        } else {
            return false;
        }
    }
    while (p < pattern.length && pattern.data[p] == '*') {
        ++p;
    }
    return p == pattern.length;
}

static bool glob_match(Text pattern, Text name)
{
    Text parts[PATH_DEPTH_LIMIT];
    size_t count = 0;
    while (name.length && count < PATH_DEPTH_LIMIT) {
        parts[count++] = next_part(&name);
    }
    if (name.length) {
        return false;
    }
    bool matched[PATH_DEPTH_LIMIT + 1] = {true};
    while (pattern.length) {
        Text part = next_part(&pattern);
        if (text_equal(part, text_from_cstr("**"))) {
            for (size_t i = 1; i <= count; ++i) {
                matched[i] = matched[i] || matched[i - 1];
            }
        } else {
            for (size_t i = count; i > 0; --i) {
                matched[i] = matched[i - 1] && segment_match(part, parts[i - 1]);
            }
            matched[0] = false;
        }
    }
    return matched[count];
}

static bool matches_any(PublishPaths paths, Text name)
{
    for (size_t i = 0; i < paths.count; ++i) {
        if (glob_match(paths.data[i], name)) {
            return true;
        }
    }
    return false;
}

static bool ends_with(Text name, const char *suffix)
{
    size_t length = strlen(suffix);
    return name.length >= length && memcmp(name.data + name.length - length, suffix, length) == 0;
}

static bool artifact_extension(Text name, const char *extension)
{
    size_t length = strlen(extension);
    if (name.length < length) {
        return false;
    }
    const char *suffix = name.data + name.length - length;
    for (size_t i = 0; i < length; ++i) {
        char code = suffix[i];
        if (code >= 'A' && code <= 'Z') {
            code = (char)(code + ('a' - 'A'));
        }
        if (code != extension[i]) {
            return false;
        }
    }
    return true;
}

static bool project_documentation(Text path)
{
    return text_equal(next_part(&path), text_from_cstr("docs"));
}

static bool selects_documentation(PublishPaths includes)
{
    for (size_t i = 0; i < includes.count; ++i) {
        Text pattern = includes.data[i];
        Text first = next_part(&pattern);
        if (text_equal(first, text_from_cstr("**")) ||
            (pattern.length && segment_match(first, text_from_cstr("docs")))) {
            return true;
        }
    }
    return false;
}

static bool starts_with(Text name, const char *prefix)
{
    size_t length = strlen(prefix);
    return name.length >= length && memcmp(name.data, prefix, length) == 0;
}

static bool skip_directory(Text name, Text path, const PublishSettings *settings)
{
    static const char *const names[] = {"build", "dist", "out", "tests", "node_modules", "__pycache__", "CMakeFiles"};
    if ((text_equal(path, text_from_cstr("docs")) && !selects_documentation(settings->includes)) ||
        text_equal(path, settings->output) || starts_with(name, "build-") ||
        starts_with(name, "cmake-build-")) {
        return true;
    }
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        if (text_equal(name, text_from_cstr(names[i]))) {
            return true;
        }
    }
    return false;
}

static bool skip_file(Text local)
{
    static const char *const filenames[] = {"blit.project", "publish.json", "xpack.json", "CMakeLists.txt", "CMakeCache.txt",
                                           "CMakePresets.json", "CMakeUserPresets.json",
                                           "Makefile", "compile_commands.json"};
    static const char *const extensions[] = {
        ".bl", ".blc", ".blpk", ".xpack", ".uiproject", ".o", ".obj", ".a", ".lib", ".exe", ".dll",
        ".so", ".dylib", ".pdb", ".swp", ".tmp", ".pyc", ".ninja",
        ".sln", ".slnx", ".vcxproj", ".vcxproj.filters", ".vcxproj.user",
    };
    for (size_t i = 0; i < sizeof filenames / sizeof *filenames; ++i) {
        if (text_equal(local, text_from_cstr(filenames[i]))) {
            return true;
        }
    }
    for (size_t i = 0; i < sizeof extensions / sizeof *extensions; ++i) {
        if (artifact_extension(local, extensions[i])) {
            return true;
        }
    }
    return false;
}

static bool select_asset(Text name, Text local, const PublishSettings *settings)
{
    if (skip_file(local)) {
        return false;
    }
    Text relative = name;
    bool included = settings->has_includes ? matches_any(settings->includes, name) :
                    !artifact_extension(local, ".md") ||
                    (text_equal(next_part(&relative), text_from_cstr("assets")) && relative.length);
    return included && !matches_any(settings->excludes, name);
}

static int visit(const char *absolute, const char *relative, const PublishSettings *m, PublishFiles *files,
                 size_t depth, Diagnostic *diag);

static int file_candidate(char *relative, const char *local, const PublishSettings *m, PublishFiles *files)
{
    Text name = text_from_cstr(relative);
    FileNames *list = NULL;
    if (ends_with(name, ".bl")) {
        if (!ends_with(name, ".test.bl") && !project_documentation(name)) {
            list = &files->scripts;
        }
    } else if (select_asset(name, text_from_cstr(local), m)) {
        list = &files->assets;
    }
    return !list ? 0 : VECTOR_PUSH(list, relative) ? 1 : -1;
}

static int visit_item(const char *directory, const char *relative, const char *local, const PublishSettings *m,
                      PublishFiles *files, size_t depth, Diagnostic *diag)
{
    if (local[0] == '.') {
        return 0;
    }
    char *path = path_combine(directory, text_from_cstr(local));
    char *name = path_combine(relative, text_from_cstr(local));
    FileInfo info = {0};
    int error = !path || !name ? ENOMEM : file_info_nofollow(path, &info);
    if (!error && !archive_path_valid(text_from_cstr(name))) {
        error = EINVAL;
    }
    if (!error && info.kind == FILE_DIRECTORY && !skip_directory(text_from_cstr(local), text_from_cstr(name), m)) {
        error = visit(path, name, m, files, depth + 1, diag);
    } else if (!error && info.kind == FILE_REGULAR) {
        int candidate = file_candidate(name, local, m, files);
        if (candidate > 0) {
            name = NULL;
        } else if (candidate < 0) {
            error = ENOMEM;
        }
    } else if (!error && info.kind == FILE_OTHER) {
        error = EINVAL;
    }
    if (error && !diag->code) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4101", "cannot package '%s': %s",
                       name ? name : local, info.kind == FILE_OTHER && error == EINVAL ?
                       "publishing requires regular files and directories" : strerror(error));
    }
    free(path);
    free(name);
    return error;
}

static int visit(const char *absolute, const char *relative, const PublishSettings *m, PublishFiles *files,
                 size_t depth, Diagnostic *diag)
{
    if (depth >= PATH_DEPTH_LIMIT) {
        return ENAMETOOLONG;
    }
    FileNames entries = {0};
    int error = file_list(absolute, &entries);
    for (size_t i = 0; !error && i < entries.count; ++i) {
        error = visit_item(absolute, relative, entries.data[i], m, files, depth, diag);
    }
    file_names_destroy(&entries);
    return error;
}

static bool allowed_dependency(Text name, const PublishSettings *settings)
{
    if (matches_any(settings->excludes, name)) return false;
    Text remaining = name;
    while (remaining.length) {
        Text part = next_part(&remaining);
        if (part.data[0] == '.') return false;
        if (!remaining.length) return !skip_file(part);
        size_t prefix = (size_t)(remaining.data - name.data) - 1;
        if (skip_directory(part, (Text){name.data, prefix}, settings)) return false;
    }
    return false;
}

static const char *add_dependency(FileNames *assets, Text path)
{
    for (size_t i = 0; i < assets->count; ++i) {
        if (text_equal(path, text_from_cstr(assets->data[i]))) return NULL;
    }
    char *name = path_combine("", path);
    if (name && VECTOR_PUSH(assets, name)) return NULL;
    free(name);
    return "out of memory including UI asset";
}

static const char *include_blueprint_assets(const char *root, const PublishSettings *settings,
                                            FileNames *assets, StringBuilder *detail)
{
    size_t selected = assets->count;
    for (size_t i = 0; i < selected; ++i) {
        Text blueprint = text_from_cstr(assets->data[i]);
        if (!ui_blueprint_path(blueprint)) continue;
        char *file = file_project_asset_path(root, blueprint);
        FileBytes bytes = {0};
        const char *failure = file ? ui_blueprint_read_file(file, &bytes) : "cannot resolve blueprint asset";
        UiBlueprint definition = {0};
        if (!failure) failure = ui_blueprint_decode_resources(&bytes, &definition);
        free(bytes.data);
        free(file);
        if (failure) string_builder_append(detail, blueprint);
        for (uint32_t r = 0; !failure && r < definition.resource_count; ++r) {
            Text asset = definition.strings[definition.resources[r].path];
            if (allowed_dependency(asset, settings)) {
                char *resource = file_project_asset_path(root, asset);
                failure = resource ? add_dependency(assets, asset) : "cannot resolve UI blueprint resource";
                free(resource);
            } else {
                failure = "required blueprint resource is excluded from publishing";
            }
            if (failure) {
                string_builder_append(detail, blueprint);
                string_builder_append(detail, text_from_cstr(" -> "));
                string_builder_append(detail, asset);
            }
        }
        ui_blueprint_destroy(&definition);
        if (failure) return failure;
    }
    return NULL;
}

typedef struct {
    const char *root;
    const PublishSettings *settings;
    FileNames *assets;
    Text theme;
    StringBuilder *detail;
} ThemeDependencies;

static const char *include_theme_resource(void *context, Text path)
{
    ThemeDependencies *dependencies = context;
    const char *failure = NULL;
    if (!allowed_dependency(path, dependencies->settings)) {
        failure = "required theme resource is excluded from publishing";
    } else {
        char *file = file_project_asset_path(dependencies->root, path);
        failure = file ? add_dependency(dependencies->assets, path) : "cannot resolve UI theme resource";
        free(file);
    }
    if (failure) {
        string_builder_append(dependencies->detail, dependencies->theme);
        string_builder_append(dependencies->detail, text_from_cstr(" -> "));
        string_builder_append(dependencies->detail, path);
    }
    return failure;
}

static const char *include_theme_assets(const char *root, const PublishSettings *settings,
                                       FileNames *assets, StringBuilder *detail)
{
    size_t selected = assets->count;
    for (size_t i = 0; i < selected; ++i) {
        Text path = text_from_cstr(assets->data[i]);
        if (!ui_theme_path(path)) continue;
        FileBytes bytes = {0};
        UiThemeDefinition definition = {0};
        const char *failure = ui_theme_read_project(root, path, &bytes, &definition);
        if (failure) string_builder_append(detail, path);
        else {
            ThemeDependencies dependencies = {root, settings, assets, path, detail};
            failure = ui_theme_visit_assets(&definition, include_theme_resource, &dependencies);
        }
        arena_destroy(&definition.arena);
        free(bytes.data);
        if (failure) return failure;
    }
    return NULL;
}

static const char *include_texture_fonts(const char *root, const PublishSettings *settings,
                                         FileNames *assets, StringBuilder *detail)
{
    size_t selected = assets->count;
    for (size_t i = 0; i < selected; ++i) {
        Text path = text_from_cstr(assets->data[i]);
        if (!texture_font_asset_path(path)) continue;
        char *file = file_project_asset_path(root, path);
        TextureFontAsset definition = {0};
        const char *failure = file ? texture_font_asset_read(NULL, file, &definition) : "cannot resolve texture font";
        if (!failure && !path_contains(root, definition.image))
            failure = "texture font source must stay inside its project";
        if (!failure) {
            const char *relative = definition.image + strlen(root);
            if (*relative == '/') ++relative;
            Text source = text_from_cstr(relative);
            char *image = allowed_dependency(source, settings) ? file_project_asset_path(root, source) : NULL;
            failure = image ? add_dependency(assets, source) : "required texture font source is missing or excluded";
            free(image);
        }
        texture_font_asset_destroy(&definition);
        free(file);
        if (failure) {
            string_builder_append(detail, path);
            return failure;
        }
    }
    return NULL;
}

bool publish_files_collect(const char *root, const PublishSettings *settings, PublishFiles *files, Diagnostic *diag)
{
    int error = visit(root, "", settings, files, 0, diag);
    if (error) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4101", "cannot scan project '%s': %s", root, strerror(error));
        return false;
    }
    StringBuilder detail = {0};
    const char *failure = include_blueprint_assets(root, settings, &files->assets, &detail);
    if (!failure) failure = include_theme_assets(root, settings, &files->assets, &detail);
    if (!failure) failure = include_texture_fonts(root, settings, &files->assets, &detail);
    if (failure) {
        Text chain = detail.string ? string_text(detail.string) : (Text){0};
        diagnostic_set(diag, NULL, (Span){0}, "BL4101", "%s%s%.*s", failure, chain.length ? ": " : "",
                       (int)(chain.length < sizeof diag->message ? chain.length : sizeof diag->message),
                       chain.data ? chain.data : "");
    }
    string_builder_destroy(&detail);
    return !failure;
}

bool publish_files_validate_ui(const char *root, const PublishFiles *files, Diagnostic *diag)
{
    Vfs vfs = {0};
    ImageCache images = {0};
    FontStore fonts = {0};
    UiAssets assets = {&vfs, &images, &fonts};
    const char *failure = vfs_init(&vfs, root);
    Text owner = text_from_cstr(root);
    StringBuilder detail = {0};
    char blueprint_issue[UI_BLUEPRINT_ERROR_BYTES], theme_issue[UI_THEME_ASSET_ERROR_BYTES];
    Heap definitions = {0};
    Value identities = {.kind = VALUE_NIL};
    for (size_t i = 0; !failure && i < files->assets.count; ++i) {
        owner = text_from_cstr(files->assets.data[i]);
        if (ui_blueprint_path(owner)) {
            failure = ui_blueprint_check_asset(root, owner, NULL, &detail);
            UiPreparedBlueprint *prepared = NULL;
            if (!failure) failure = ui_blueprint_prepare(assets, owner, &prepared, blueprint_issue);
            if (prepared) ui_blueprint_release(prepared);
        } else if (ui_theme_path(owner)) {
            UiThemeResource *theme = NULL;
            failure = ui_theme_load(assets, root, owner, &theme, theme_issue);
            ui_theme_release(theme);
        } else if (blit_defs_path(owner)) {
            Value document;
            failure = blit_defs_read(root, owner, &definitions, 0, (AllocationSite){0}, &document);
            if (!failure) {
                HeapStatus status = HEAP_OK;
                if (identities.kind == VALUE_NIL)
                    status = heap_make_dict(&definitions, TYPE_STRING, TYPE_ANY, false, 0, (AllocationSite){0}, &identities);
                Value id = ui_contract_field(&definitions, document, "id"), previous;
                if (status == HEAP_OK) status = heap_dict_get(&definitions, identities, id, &previous);
                if (status == HEAP_OK && value_type(previous) == TYPE_STRING) {
                    failure = "duplicate shared definition resource identity";
                    string_builder_append(&detail, value_string_text(previous));
                    string_builder_append(&detail, text_from_cstr(" -> "));
                    string_builder_append(&detail, owner);
                } else if (status == HEAP_OK) status = heap_dict_set(&definitions, identities, id, value_string(owner), TYPE_ANY);
                if (status != HEAP_OK) failure = heap_status_message(status);
                ui_contract_release_value(&definitions, document);
            }
        }
    }
    heap_destroy(&definitions);
    if (failure) {
        Text where = detail.string ? string_text(detail.string) : owner;
        diagnostic_set(diag, NULL, (Span){0}, "BL4101", "unresolved UI dependency: %.*s: %s",
                       (int)where.length, where.data, failure);
    }
    string_builder_destroy(&detail);
    font_store_destroy(&fonts);
    vfs_destroy(&vfs);
    return !failure;
}

int publish_output_path(const char *root, Text relative, char **absolute)
{
    if (!archive_path_valid(relative)) {
        return EINVAL;
    }
    char *path = path_combine(root, relative);
    if (!path) {
        return ENOMEM;
    }
    size_t start = strlen(root);
    if (root[start - 1] != '/') {
        ++start;
    }
    int error = 0;
    for (size_t i = start; !error; ++i) {
        char saved = path[i];
        if (saved == '/' || !saved) {
            path[i] = '\0';
            error = file_mkdir_new(path);
            if (error == EEXIST) {
                FileInfo info;
                error = file_info_nofollow(path, &info);
                if (!error && info.kind != FILE_DIRECTORY) {
                    error = ENOTDIR;
                }
            }
            path[i] = saved;
            if (!saved) {
                break;
            }
        }
    }
    if (error) {
        free(path);
    } else {
        *absolute = path;
    }
    return error;
}
