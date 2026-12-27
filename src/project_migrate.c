#include "project_init.h"
#include "project_manifest.h"
#include "publish_manifest.h"
#include "json.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const char *migrate(const char *root)
{
    char *destination = path_combine(root, text_from_cstr(BLIT_PROJECT_FILE));
    char *legacy = NULL;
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
    if (!failure && !legacy) failure = "no publish.json to migrate";

    Heap *heap = &publish.heap;
    Value document = publish.document, encoded = {0};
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
    return failure;
}

int migrate_project(int argc, char **argv)
{
    bool help = argc == 1 && strcmp(argv[0], "--help") == 0;
    if (argc > 1 || help) {
        fputs("Usage: blit migrate [DIRECTORY]\n", help ? stdout : stderr);
        return help ? EXIT_SUCCESS : 2;
    }
    const char *input = argc ? argv[0] : ".";
    char *path = NULL, *root = NULL;
    const char *failure = path_normalize(text_from_cstr(input), &path);
    if (!failure) {
        root = path_real(path, true);
        if (!root) failure = "expected an existing project directory";
    }
    if (!failure) failure = migrate(root);
    if (failure) {
        fprintf(stderr, "Cannot migrate '%s': %s", input, failure);
        fputc('\n', stderr);
    }
    free(root);
    free(path);
    return failure ? EXIT_FAILURE : EXIT_SUCCESS;
}
