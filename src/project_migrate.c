#include "project_init.h"
#include "project_manifest.h"
#include "publish_manifest.h"
#include "ui_workspace.h"
#include "wire.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const char *migrate(const char *root, const char *selected, StringBuilder *detail)
{
    char *destination = path_combine(root, text_from_cstr(BLIT_PROJECT_FILE));
    char *legacy = NULL, *ui_path = NULL;
    FileInfo info;
    int code = destination ? file_info_nofollow(destination, &info) : ENOMEM;
    const char *failure = code == ENOENT ? NULL : code ? strerror(code) : "blit.project already exists; it was not modified";
    PublishManifest publish = {0}, validation = {0};
    Diagnostic diag = {0};
    if (!failure) {
        code = project_manifest_at(root, BLIT_LEGACY_PUBLISH_FILE, &legacy);
        if (code && code != ENOENT) failure = "publish.json must be a readable regular file";
        else if (legacy && !publish_manifest_load(&publish, legacy, path_basename(root), false, &diag)) {
            diagnostic_print(stderr, &diag);
            failure = "invalid publish.json";
        }
    }
    if (!failure && selected) {
        ui_path = file_project_asset_path(root, path_basename(selected));
        if (!ui_path) failure = "cannot open selected .uiproject";
    } else if (!failure) failure = ui_workspace_find_legacy(root, &ui_path);
    if (!failure && !legacy && !ui_path) failure = "no publish.json or .uiproject to migrate";

    Heap *heap = &publish.heap;
    Value document = publish.document, ui = {0}, settings = {0}, encoded = {0};
    HeapStatus status = HEAP_OK;
    if (!failure && !legacy) status = heap_make_dict(heap, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &document);
    if (!failure && !status && ui_path) {
        UiWorkspaceContext context = {.heap = heap, .detail = detail};
        failure = ui_workspace_read(context, ui_path, &settings);
        if (!failure) failure = ui_workspace_validate_settings(heap, settings, true, detail);
        if (!failure && wire_get(heap, document, "ui").kind != VALUE_NIL)
            failure = "publish.json already has a ui section; reconcile it with the .uiproject before migrating";
        const char *const identities[] = {"name", "id"};
        const Text publishing[] = {publish.name, publish.id};
        for (size_t i = 0; !failure && !status && i < 2; ++i) {
            Value value = wire_get(heap, settings, identities[i]);
            if (value.kind == VALUE_NIL) continue;
            if (legacy && !text_equal(wire_text(value), publishing[i])) {
                failure = i == 0 ? "conflicting project names in publish.json and .uiproject (including publishing defaults)" :
                                   "conflicting project IDs in publish.json and .uiproject (including publishing defaults)";
            } else if (!legacy) {
                status = heap_dict_insert(heap, document, value_string(text_from_cstr(identities[i])), value, TYPE_ANY, true);
            }
        }
        if (!failure && !status) status = heap_make_dict(heap, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &ui);
        if (!failure && !status) status = ui_workspace_copy_authoring(heap, settings, ui);
        if (!failure && !status) status = heap_dict_insert(heap, document, value_string(text_from_cstr("ui")), ui, TYPE_ANY, true);
    }
    if (!failure && status) failure = heap_status_message(status);
    if (!failure) failure = json_encode_pretty(heap, document, 1024 * 1024, &encoded);
    if (!failure) {
        Text text = value_string_text(encoded);
        FileBytes bytes = {.data = malloc(text.length), .count = text.length};
        if (!bytes.data) failure = "cannot allocate project manifest";
        else {
            memcpy(bytes.data, text.data, text.length);
            if (!publish_manifest_decode(&validation, destination, bytes, false, path_basename(root), &diag)) {
                diagnostic_print(stderr, &diag);
                failure = "the migrated settings do not form a valid blit.project";
            } else {
                StagedFile stage = {0};
                code = file_stage(destination, &stage);
                if (!code) code = file_write(&stage.file, (const uint8_t *)text.data, text.length);
                if (!code) code = file_commit_new(&stage, destination);
                file_discard(&stage);
                if (code) failure = strerror(code);
            }
        }
    }
    if (!failure) printf("Created %s; legacy files were kept.\n", destination);
    value_release(encoded);
    publish_manifest_destroy(&validation);
    publish_manifest_destroy(&publish);
    free(destination);
    free(legacy);
    free(ui_path);
    return failure;
}

int migrate_project(int argc, char **argv)
{
    bool help = argc == 1 && strcmp(argv[0], "--help") == 0;
    if (argc > 1 || help) {
        fputs("Usage: blit migrate [DIRECTORY|FILE.uiproject]\n", help ? stdout : stderr);
        return help ? EXIT_SUCCESS : 2;
    }
    const char *input = argc ? argv[0] : ".";
    char *path = NULL, *root = NULL;
    const char *selected = NULL;
    const char *failure = path_normalize(text_from_cstr(input), &path);
    if (!failure) {
        root = path_real(path, true);
        if (!root && text_equal(path_extension(path), text_from_cstr("uiproject"))) {
            char *directory = path_directory(path);
            if (directory) root = path_real(directory, true);
            free(directory);
            selected = path;
        }
        if (!root) failure = "expected an existing project directory or .uiproject file";
    }
    StringBuilder detail = {0};
    if (!failure) failure = migrate(root, selected, &detail);
    if (failure) {
        fprintf(stderr, "Cannot migrate '%s': %s", input, failure);
        if (detail.string) {
            Text shown = string_text(detail.string);
            fprintf(stderr, " [%.*s]", (int)shown.length, shown.data);
        }
        fputc('\n', stderr);
    }
    string_builder_destroy(&detail);
    free(root);
    free(path);
    return failure ? EXIT_FAILURE : EXIT_SUCCESS;
}
