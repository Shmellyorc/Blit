#include "project_init.h"
#include "project_manifest.h"
#include "ui_workspace.h"
#include "file_system.h"
#include "paths.h"
#include "publish_manifest.h"
#include "wire.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const char starter[] =
    "import window\n"
    "import input\n"
    "import math\n"
    "import draw as paint\n"
    "\n"
    "player := vec2(240, 135)\n"
    "\n"
    "fn enter()\n"
    "    window.create(960, 540, \"Blit Game\", 480, 270, window.scale.FIT)\n"
    "    window.set_fps_cap(60)\n"
    "end\n"
    "\n"
    "fn update(delta : number)\n"
    "    if input.key_pressed(\"Escape\") then\n"
    "        window.close()\n"
    "        return\n"
    "    end\n"
    "    direction := vec2(0, 0)\n"
    "    if input.key_down(\"Left\") then direction.x -= 1 end\n"
    "    if input.key_down(\"Right\") then direction.x += 1 end\n"
    "    if input.key_down(\"Up\") then direction.y -= 1 end\n"
    "    if input.key_down(\"Down\") then direction.y += 1 end\n"
    "    player += direction * (160 * delta)\n"
    "    player.x = math.clamp(player.x, 12, 468)\n"
    "    player.y = math.clamp(player.y, 42, 258)\n"
    "end\n"
    "\n"
    "fn draw()\n"
    "    paint.clear(#14212b)\n"
    "    paint.text(\"Arrow keys to move  /  Esc to exit\", vec2(16, 14), #f8e7ca, size = 14)\n"
    "    paint.rect(rect(player.x - 8, player.y - 8, 16, 16), #7bd5a9)\n"
    "end\n"
    "\n"
    "fn exit()\n"
    "end\n";

static int usage(bool creating, FILE *out, int status)
{
    fputs(creating ? "Usage: blit new DIRECTORY\n" : "Usage: blit init [DIRECTORY]\n", out);
    return status;
}

static void manifest_text(WireOutput *manifest, const char *root)
{
    Text name = path_basename(root);
    if (!name.length || (name.length == 1 && name.data[0] == '/')) {
        name = text_from_cstr("Blit Game");
    }
    char id[96];
    publish_default_id(name, id);

    wire_raw(manifest, "{\n  \"$schema\": ");
    wire_cstr(manifest, BLIT_PROJECT_SCHEMA_URL);
    wire_raw(manifest, ",\n  \"name\": ");
    wire_string(manifest, name);
    wire_raw(manifest, ",\n  \"id\": ");
    wire_cstr(manifest, id);
    wire_raw(manifest, ",\n  \"version\": \"1.0.0\",\n  \"entry\": \"main.bl\"\n}\n");
}

typedef struct {
    char *path;
    FileKind kind;
    bool missing;
    bool created;
    StagedFile stage;
} ScaffoldPath;

static int preflight(ScaffoldPath *item, const char *root, const char *name)
{
    item->path = path_combine(root, text_from_cstr(name));
    if (!item->path) {
        return ENOMEM;
    }
    FileInfo info;
    int status = file_info(item->path, &info);
    if (status == ENOENT) {
        item->missing = true;
        return 0;
    }
    return status ? status : info.kind == item->kind ? 0 : EEXIST;
}

static int stage_file(ScaffoldPath *item, Text content)
{
    if (!item->missing) {
        return 0;
    }
    int error = file_stage(item->path, &item->stage);
    if (!error) {
        error = file_write(&item->stage.file, (const uint8_t *)content.data, content.length);
    }
    return error;
}

static int install_path(ScaffoldPath *item)
{
    if (!item->missing) {
        return 0;
    }
    int error = item->kind == FILE_DIRECTORY ? file_mkdir_new(item->path) :
                file_commit_new(&item->stage, item->path);
    if (!error) {
        item->created = true;
    } else if (error == EEXIST) {
        FileInfo info;
        if (!file_info(item->path, &info) && info.kind == item->kind) {
            return 0;
        }
    }
    return error;
}

static bool scaffold(const char *root, bool creating)
{
    static const char *const names[] = {"assets", "main.bl", BLIT_PROJECT_FILE};
    ScaffoldPath paths[] = {{.kind = FILE_DIRECTORY}, {.kind = FILE_REGULAR}, {.kind = FILE_REGULAR}};
    WireOutput manifest = {0};
    int status = 0;
    size_t item = 0;
    if (!creating) {
        char *existing = NULL;
        status = project_manifest_at(root, BLIT_PROJECT_FILE, &existing);
        free(existing);
        if (status == ENOENT) {
            char *legacy = NULL;
            status = project_manifest_at(root, BLIT_LEGACY_PUBLISH_FILE, &legacy);
            free(legacy);
            legacy = NULL;
            const char *error = status == ENOENT ? ui_workspace_find_legacy(root, &legacy) : NULL;
            bool conflict = status != ENOENT || legacy || error;
            free(legacy);
            if (conflict) {
                fprintf(stderr, "Legacy configuration in '%s'; use blit migrate before blit init.\n", root);
                return false;
            }
        }
        status = 0;
    }
    for (; item < sizeof paths / sizeof *paths; ++item) {
        if ((status = preflight(&paths[item], root, names[item]))) {
            break;
        }
    }
    if (!status) {
        item = 1;
        status = stage_file(&paths[item], (Text){starter, sizeof starter - 1});
    }
    if (!status && paths[2].missing) {
        item = 2;
        manifest_text(&manifest, root);
        status = manifest.failed ? ENOMEM : stage_file(&paths[item], string_text(manifest.builder.string));
    }
    for (item = status ? item : 0; !status && item < sizeof paths / sizeof *paths; ++item) {
        if ((status = install_path(&paths[item]))) {
            break;
        }
    }
    if (status) {
        fprintf(stderr, "cannot initialize '%s' in '%s': %s\n", names[item], root, strerror(status));
    }
    for (size_t i = sizeof paths / sizeof *paths; i; --i) {
        ScaffoldPath *path = &paths[i - 1];
        file_discard(&path->stage);
        if (status && creating && path->created) {
            file_remove(path->path);
        }
        free(path->path);
    }
    string_builder_destroy(&manifest.builder);
    return status == 0;
}

int init_project(int argc, char **argv)
{
    bool creating = strcmp(argv[0], "new") == 0;
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        return usage(creating, stdout, EXIT_SUCCESS);
    }
    if (argc > 2 || (creating && argc != 2)) {
        return usage(creating, stderr, 2);
    }
    const char *destination = argc == 2 ? argv[1] : ".";
    char *normalized = NULL;
    const char *invalid = path_normalize(text_from_cstr(destination), &normalized);
    if (invalid) {
        fprintf(stderr, "invalid project directory '%s': %s\n", destination, invalid);
        return EXIT_FAILURE;
    }
    if (creating) {
        int status = file_mkdir_new(normalized);
        if (status) {
            fprintf(stderr, "cannot create project directory '%s': %s\n", destination, strerror(status));
            free(normalized);
            return EXIT_FAILURE;
        }
    }
    char *root = path_real(normalized, true);
    bool ok = false;
    if (!root) {
        fprintf(stderr, "cannot open project directory '%s': %s\n", destination, strerror(errno));
    } else {
        ok = scaffold(root, creating);
    }
    if (ok) {
        printf("Initialized Blit project in %s\n", root);
    } else if (creating) {
        file_remove(normalized);
    }
    free(root);
    free(normalized);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
