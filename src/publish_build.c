#include "publish_build.h"
#include "aot.h"
#include "game_package.h"
#include "paths.h"
#include "platform.h"
#include "project_manifest.h"
#include "program_image.h"
#include "publish_files.h"
#include "publish_target.h"
#include "publish_platform.h"
#include "wire.h"

#include <errno.h>
#include <monocypher.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <SDL3/SDL_timer.h>
#endif

#include "blit_notices.h"

typedef enum { BACKEND_AUTO, BACKEND_VM, BACKEND_JIT, BACKEND_AOT } BuildBackend;

typedef struct {
    const char *entry;
    const char *project;
    const char *profile;
    PublishTarget target;
    BuildBackend backend;
    const char *c_compiler;
    bool xpack;
} BuildOptions;

typedef struct {
    PublishManifest manifest;
    ArchiveCompressionCache *compression_cache;
    const PublishSettings *settings;
    const PublishProfile *profile;
    PublishFiles files;
    Program program;
    Program stage;
    Program check;
    FileBytes image;
    char *root;
    char *explicit_entry;
    char *resolved_entry;
    char *config;
    char *output;
    BuildBackend backend;
    const char *c_compiler;
    Diagnostic diag;
} Build;

static int usage(FILE *out, int status)
{
    fputs("Usage: blit build [ENTRY.bl] [--project DIRECTORY|MANIFEST] [--target TARGET | --profile NAME] [--backend auto|vm|jit|aot] [--cc COMPILER]\n"
          "       blit build --xpack\n", out);
    return status;
}

static bool fail_path(Build *build, Text path, const char *message)
{
    diagnostic_set(&build->diag, NULL, (Span){0}, "BL4101", "%.*s: %s", (int)path.length, path.data, message);
    return false;
}

static bool fail(Build *build, const char *path, const char *message)
{
    return fail_path(build, text_from_cstr(path), message);
}

static bool project_open(Build *build, BuildOptions options)
{
    build->root = path_real(options.project ? options.project : ".", true);
    if (!build->root && options.project) {
        char *normalized = NULL;
        const char *error = path_normalize(text_from_cstr(options.project), &normalized);
        if (error) return fail(build, options.project, error);
        Text name = path_basename(normalized);
        if (!project_manifest_canonical(normalized) && !text_equal(name, text_from_cstr(BLIT_LEGACY_PUBLISH_FILE))) {
            free(normalized);
            return fail(build, options.project, "expected a project directory, blit.project or publish.json");
        }
        char *directory = path_directory(normalized);
        build->root = directory ? path_real(directory, true) : NULL;
        free(directory);
        int status = build->root ? project_manifest_at(build->root, name.data, &build->config) : ENOENT;
        free(normalized);
        if (status || !build->config) return fail(build, options.project, "cannot open project manifest");
    }
    if (!build->root) {
        return fail(build, ".", "cannot resolve project directory");
    }
    if (options.entry) {
        build->explicit_entry = path_real(options.entry, false);
        if (!build->explicit_entry) return fail(build, options.entry, strerror(errno));
    }
    const char *config = options.xpack ? "xpack.json" : BLIT_LEGACY_PUBLISH_FILE;
    if (!options.xpack && !build->config) {
        int status = options.project ? project_manifest_at(build->root, BLIT_PROJECT_FILE, &build->config) :
                     project_manifest_find(build->root, &build->config);
        if (status != ENOENT && status) return fail(build, build->config ? build->config : build->root,
                                                    "cannot read a regular blit.project manifest");
        if (build->config) {
            char *root = path_directory(build->config);
            if (!root) return fail(build, build->config, "cannot determine project directory");
            free(build->root);
            build->root = root;
        }
    }
    if (build->config) goto load;
    build->config = path_combine(build->root, text_from_cstr(config));
    if (!build->config) {
        return fail(build, build->root, "cannot allocate manifest path");
    }
    FileInfo info;
    int error = file_info_nofollow(build->config, &info);
    if (!error && info.kind != FILE_REGULAR) {
        return fail(build, build->config, "manifest must be a regular file");
    }
    if (error && error != ENOENT) {
        return fail(build, build->config, strerror(error));
    }
    if (error == ENOENT && options.entry && !options.project) {
        char *entry_root = path_directory(build->explicit_entry);
        if (!entry_root) return fail(build, build->explicit_entry, "cannot determine project directory");
        free(build->root);
        free(build->config);
        build->root = entry_root;
        error = project_manifest_find(entry_root, &build->config);
        if (!error) {
            build->root = path_directory(build->config);
            free(entry_root);
            if (!build->root) return fail(build, build->config, "cannot determine project directory");
            goto load;
        }
        if (error != ENOENT) return fail(build, build->config ? build->config : entry_root,
                                         "cannot read a regular blit.project manifest");
        build->config = path_combine(build->root, text_from_cstr(config));
        if (!build->config) return fail(build, build->root, "cannot allocate manifest path");
        error = file_info_nofollow(build->config, &info);
        if ((!error && info.kind != FILE_REGULAR) || (error && error != ENOENT)) {
            return fail(build, build->config, "cannot read a regular manifest file");
        }
    }
load:
    if (build->explicit_entry && !path_contains(build->root, build->explicit_entry)) {
        return fail(build, build->explicit_entry, "entry must stay inside the configured project");
    }
    return publish_manifest_load(&build->manifest, build->config, path_basename(build->root), options.xpack,
                                 &build->diag);
}

static bool resolve_entry(Build *build, Text entry)
{
    if (build->explicit_entry || !entry.length) {
        return true;
    }
    build->resolved_entry = file_project_asset_path(build->root, entry);
    return build->resolved_entry || fail_path(build, entry, strerror(errno));
}

static bool compile_scene(Build *build, Text scene)
{
    char *file = file_project_asset_path(build->root, scene);
    if (!file) {
        return fail_path(build, scene, strerror(errno));
    }
    free(file);
    Module *entry = NULL;
    if (!program_stage_scene(&build->stage, &build->program, &build->program.types, scene, &entry,
                             &build->diag)) {
        return false;
    }
    if (build->stage.root) {
        program_commit_extension(&build->program, &build->stage);
    }
    return true;
}

static bool compile_project(Build *build, bool xpack)
{
    Program *program = &build->program;
    const PublishSettings *settings = build->settings;
    const char *entry = build->explicit_entry ? build->explicit_entry : build->resolved_entry;
    program->debug_info = settings->debug;
    if (!program_load(program, entry, build->root, &build->diag) ||
        !program_compile_modules(program, &build->diag) || !program_entry_callbacks(program, xpack, &build->diag)) {
        return false;
    }
    for (size_t i = 0; i < build->files.scripts.count; ++i) {
        if (!compile_scene(build, text_from_cstr(build->files.scripts.data[i]))) {
            return false;
        }
    }
    for (size_t i = 0; i < settings->scripts.count; ++i) {
        if (!compile_scene(build, settings->scripts.data[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < program->warnings.count; ++i) {
        diagnostic_print(stderr, &program->warnings.data[i]);
    }
    return program_image_write(program, &build->image, &build->diag) &&
           program_image_read(&build->check, &build->image, build->root, xpack, &build->diag);
}

static const char *add_asset(Archive *archive, const char *root, Text name, Text member)
{
    char *path = file_project_asset_path(root, name);
    if (!path) {
        return strerror(errno);
    }
    FileStream input = {0};
    int status = file_open(path, FILE_MODE_READ, &input);
    free(path);
    const char *error = status ? strerror(status) : archive_add_stream(archive, member, &input);
    status = file_close(&input);
    return error ? error : status ? strerror(status) : NULL;
}

static const char *write_manifest(Archive *archive, const Build *build, PublishTarget target)
{
    const PublishManifest *m = &build->manifest;
    WireOutput metadata = {0};
    wire_raw(&metadata, "{\"name\":");
    wire_string(&metadata, m->name);
    wire_raw(&metadata, ",\"id\":");
    wire_string(&metadata, m->id);
    wire_raw(&metadata, ",\"version\":");
    wire_string(&metadata, m->version);
    wire_raw(&metadata, ",\"author\":");
    wire_string(&metadata, m->author);
    wire_raw(&metadata, ",\"description\":");
    wire_string(&metadata, m->description);
    wire_raw(&metadata, ",\"target\":");
    wire_cstr(&metadata, publish_target_name(target));
    wire_raw(&metadata, ",\"mode\":");
    wire_cstr(&metadata, build->settings->debug ? "debug" : "release");
    Text os = platform_tag(publish_target_platform(target));
    FeatureTags tags = build->profile ? build->profile->tags : (FeatureTags){&os, 1};
    wire_raw(&metadata, ",\"tags\":[");
    for (size_t i = 0; i < tags.count; ++i) {
        if (i) {
            wire_raw(&metadata, ",");
        }
        wire_string(&metadata, tags.data[i]);
    }
    wire_raw(&metadata, "]");
    if (m->icon.length) {
        wire_raw(&metadata, ",\"icon\":\".blit/icon\"");
    }
    wire_raw(&metadata, "}\n");
    Text json = metadata.builder.string ? string_text(metadata.builder.string) : (Text){0};
    const char *error = metadata.failed ? "cannot encode game metadata" :
                        archive_add(archive, text_from_cstr(BLIT_GAME_MANIFEST),
                                    (const uint8_t *)json.data, json.length);
    string_builder_destroy(&metadata.builder);
    return error;
}

static bool write_pack(Build *build, const char *path, PublishTarget target, bool xpack,
                       const uint8_t *notices, size_t notice_size)
{
    Archive *archive = NULL;
    PublishManifest *m = &build->manifest;
    const PublishSettings *settings = build->settings;
    uint8_t key[ARCHIVE_KEY_LENGTH] = {0};
    const char *error = settings->encryption ? game_package_key(key) : NULL;
    if (!error) {
        error = archive_create(path, settings->compression ? COMPRESSION_ZSTD : COMPRESSION_STORE, 0, true,
                               settings->encryption ? key : NULL, &archive);
    }
    crypto_wipe(key, sizeof key);
    if (!error && build->compression_cache) {
        archive_use_compression_cache(archive, build->compression_cache);
    }
    if (!error && build->image.count) {
        error = archive_add(archive, text_from_cstr(BLIT_GAME_PROGRAM), build->image.data, build->image.count);
    }
    if (!error && (build->backend == BACKEND_JIT || build->backend == BACKEND_AOT)) {
        const uint8_t *backend = (const uint8_t *)(build->backend == BACKEND_AOT ? "aot" : "jit");
        error = archive_add(archive, text_from_cstr(BLIT_GAME_BACKEND), backend, 3);
    }
    if (!error) {
        error = archive_add(archive, text_from_cstr(BLIT_GAME_NOTICES),
                            notices, notice_size);
    }
    if (!error) {
        error = xpack ? archive_add(archive, text_from_cstr(BLIT_XPACK_MANIFEST), m->bytes.data, m->bytes.count) :
                write_manifest(archive, build, target);
    }
    if (!error && m->icon.length) {
        error = add_asset(archive, build->root, m->icon, text_from_cstr(".blit/icon"));
        if (error) {
            diagnostic_set(&build->diag, NULL, (Span){0}, "BL4101", "%s: cannot package icon '%.*s': %s",
                           xpack ? "XPack" : publish_target_name(target), (int)m->icon.length, m->icon.data, error);
        }
    }
    for (size_t i = 0; !error && i < build->files.assets.count; ++i) {
        Text member = text_from_cstr(build->files.assets.data[i]);
        error = add_asset(archive, build->root, member, member);
        if (error) {
            fail_path(build, member, error);
        }
    }
    if (!error) {
        error = archive_finish(archive);
    }
    archive_release(archive);
    return !error || fail(build, path, error);
}

static const char *output_configuration(const Build *build)
{
    return build->settings->debug ? "debug" : "release";
}

static char *reserve_output(Build *build, const char *target, char **destination)
{
    // Browser runtime IDs use a web- prefix. Output directories use the architecture.
    if (strncmp(target, "web-wasm", 8) == 0) {
        target += 4;
    }
    char *configuration = NULL;
    int error = publish_output_path(build->output, text_from_cstr(output_configuration(build)), &configuration);
    char staging_name[64];
    snprintf(staging_name, sizeof staging_name, ".%s-staging", target);
    char *stage = configuration ? path_combine(configuration, text_from_cstr(staging_name)) : NULL;
    char *final = configuration ? path_combine(configuration, text_from_cstr(target)) : NULL;
    free(configuration);
    if (!error) {
        error = stage && final ? file_mkdir_new(stage) : ENOMEM;
    }
    if (error) {
        fail(build, stage ? stage : build->output,
             error == EEXIST ? "staging path already exists. Wait for any active build to finish. "
                               "If an interrupted build left this path behind, move it aside and retry" :
                               strerror(error));
        free(stage);
        free(final);
        return NULL;
    }
    *destination = final;
    return stage;
}

static int archive_output(Build *build, const char *destination, char **previous)
{
    FileInfo info;
    int error = file_info_nofollow(destination, &info);
    if (error) {
        return error == ENOENT ? 0 : error;
    }
    if (info.kind != FILE_DIRECTORY) {
        return ENOTDIR;
    }
    Text target = path_basename(destination);
    char relative[96];
    snprintf(relative, sizeof relative, ".previous/%s/%.*s", output_configuration(build),
             (int)target.length, target.data);
    char *history = NULL;
    error = publish_output_path(build->output, text_from_cstr(relative), &history);
    if (error) {
        return error;
    }
    for (unsigned attempt = 1; attempt <= 1000; ++attempt) {
        char number[8];
        snprintf(number, sizeof number, "%u", attempt);
        char *candidate = path_combine(history, text_from_cstr(number));
        error = candidate ? file_info_nofollow(candidate, &info) : ENOMEM;
        if (error == ENOENT) {
            error = file_move(destination, candidate);
#ifdef _WIN32
            // Windows can briefly retain an executable mapping after the player exits.
            for (unsigned retry = 0; error == EACCES && retry < 40; ++retry) {
                SDL_Delay(50);
                error = file_move(destination, candidate);
            }
#endif
            if (!error) {
                *previous = candidate;
                break;
            }
        } else if (!error) {
            free(candidate);
            error = EEXIST;
            continue;
        }
        free(candidate);
        break;
    }
    free(history);
    return error;
}

static bool finish_output(Build *build, const char *stage, const char *destination, const char *entry)
{
    char *result = path_combine(destination, path_basename(entry));
    char *previous = NULL;
    int error = result ? archive_output(build, destination, &previous) : ENOMEM;
    if (!error) {
        error = file_move(stage, destination);
        if (error && previous) {
            int restore = file_move(previous, destination);
            if (restore) {
                fail(build, previous, "could not restore the previous output from this directory");
                free(previous);
                free(result);
                return false;
            }
        }
    }
    if (!error) {
        puts(result);
    }
    free(previous);
    free(result);
    return !error || fail(build, destination, strerror(error));
}

static bool combine_notices(const RuntimeBundle *runtime, FileBytes *result)
{
    size_t length = sizeof blit_license_notices + runtime->notices.count;
    uint8_t *buffer = malloc(length);
    if (!buffer) {
        return false;
    }
    memcpy(buffer, blit_license_notices, sizeof blit_license_notices);
    if (runtime->notices.count) {
        memcpy(buffer + sizeof blit_license_notices, runtime->notices.data, runtime->notices.count);
    }
    *result = (FileBytes){buffer, length, length};
    return true;
}

static bool ship_libraries(Build *build, const RuntimeBundle *runtime, const char *directory, const char *location,
                           char **lib_directory)
{
    if (!runtime->libraries.count) {
        return true;
    }
    *lib_directory = path_combine(directory, text_from_cstr(location));
    char *source = path_combine(runtime->root, text_from_cstr("lib"));
    int error = !source || !*lib_directory ? ENOMEM : !*location ? 0 : file_mkdir_new(*lib_directory);
    for (size_t i = 0; !error && i < runtime->libraries.count; ++i) {
        Text name = text_from_cstr(runtime->libraries.data[i]);
        char *from = path_combine(source, name), *to = path_combine(*lib_directory, name);
        FileStream input;
        error = from && to ? file_open(from, FILE_MODE_READ, &input) : ENOMEM;
        if (!error) {
            error = file_copy(&input, to, NULL);
        }
        free(from);
        free(to);
    }
    free(source);
    return !error || fail(build, directory, strerror(error));
}

static void discard_libraries(const RuntimeBundle *runtime, const char *directory, bool remove_directory)
{
    if (!directory) {
        return;
    }
    for (size_t i = 0; i < runtime->libraries.count; ++i) {
        char *item = path_combine(directory, text_from_cstr(runtime->libraries.data[i]));
        if (item) {
            file_remove(item);
        }
        free(item);
    }
    if (remove_directory) {
        file_remove(directory);
    }
}

static bool deliver_macos(Build *build, const RuntimeBundle *runtime)
{
    char *destination = NULL;
    char *output = reserve_output(build, publish_target_name(PUBLISH_MACOS_UNIVERSAL), &destination);
    if (!output) {
        return false;
    }
    PublishManifest *m = &build->manifest;
    char app[110], exe[110], sidecar[120];
    snprintf(app, sizeof app, "%.*s.app", (int)m->id.length, m->id.data);
    snprintf(exe, sizeof exe, "game-%.*s", (int)m->id.length, m->id.data);
    snprintf(sidecar, sizeof sidecar, "%s.blpk", app);
    enum { APP, CONTENTS, MACOS, RESOURCES, PLAYER, PLIST, ICON, DESCRIPTOR, NOTICES, PACK, PATHS };
    char *paths[PATHS] = {0};
    const PublishSettings *settings = build->settings;
    const char *names[] = {app, "Contents", "MacOS", "Resources", exe, "Info.plist",
                           "AppIcon.icns", "BlitGame", "LICENSES.txt", settings->embedded ? "game.blpk" : sidecar};
    int parents[] = {-1, APP, CONTENTS, CONTENTS, MACOS, CONTENTS, RESOURCES, RESOURCES, RESOURCES,
                     settings->embedded ? RESOURCES : -1};
    const char *error = NULL;
    for (size_t i = 0; !error && i < PATHS; ++i) {
        int parent = parents[i];
        paths[i] = path_combine(parent < 0 ? output : paths[parent], text_from_cstr(names[i]));
        int status = !paths[i] ? ENOMEM : i <= RESOURCES ? file_mkdir_new(paths[i]) : 0;
        if (status) {
            error = strerror(status);
        }
    }
    FileBytes notices = {0};
    char *libraries = NULL;
    if (!error && !combine_notices(runtime, &notices)) {
        error = "cannot allocate app notices";
    }
    if (!error && (!ship_libraries(build, runtime, paths[CONTENTS], "Frameworks", &libraries) ||
                   !write_pack(build, paths[PACK], PUBLISH_MACOS_UNIVERSAL, false, notices.data, notices.count))) {
        error = "cannot write app content";
    }
    if (!error) {
        int status = file_replace_bytes(paths[NOTICES], notices.data, notices.count);
        error = status ? strerror(status) : NULL;
    }
    if (!error) {
        error = publish_macos_metadata(m, exe, paths[PLIST], paths[ICON], build->root);
    }
    if (!error) {
        error = game_package_bundle_info(paths[PACK], paths[DESCRIPTOR], settings->embedded, settings->encryption);
    }
    if (!error) {
        error = publish_copy_executable(runtime->player, paths[PLAYER]);
    }
    bool ok = error ? fail(build, output, error) : finish_output(build, output, destination, paths[APP]);
    if (!ok) {
        discard_libraries(runtime, libraries, true);
        for (size_t i = PATHS; i > 0; --i) {
            if (paths[i - 1]) {
                file_remove(paths[i - 1]);
            }
        }
        file_remove(output);
    }
    for (size_t i = 0; i < PATHS; ++i) {
        free(paths[i]);
    }
    free(libraries);
    free(notices.data);
    free(output);
    free(destination);
    return ok;
}

static bool deliver_browser(Build *build, PublishTarget target, const RuntimeBundle *runtime)
{
    enum {
        PAGE = 0, PACK = BROWSER_RUNTIME_FILE_COUNT, NOTICES, METADATA, PATH_COUNT,
    };
    char *destination = NULL;
    char *directory = reserve_output(build, publish_target_name(target), &destination);
    if (!directory) {
        return false;
    }
    char *paths[PATH_COUNT] = {0};
    char *bin = path_combine(runtime->root, text_from_cstr("bin"));
    char *player_bin = path_directory(runtime->player);
    FileBytes notices = {0};
    int error = bin && player_bin && combine_notices(runtime, &notices) ? 0 : ENOMEM;
    for (size_t i = 0; !error && i < PATH_COUNT; ++i) {
        static const char *const data_names[] = {"game.blpk", "LICENSES.txt", "game.json"};
        Text name = text_from_cstr(i < PACK ? browser_runtime_files[i] : data_names[i - PACK]);
        paths[i] = path_combine(directory, name);
        if (!paths[i]) {
            error = ENOMEM;
        } else if (i < PACK) {
            const char *root = i < BROWSER_RUNTIME_PLAYER_INDEX ? bin : player_bin;
            char *source = path_combine(root, name);
            FileStream input = {0};
            error = source ? file_open(source, FILE_MODE_READ, &input) : ENOMEM;
            if (!error) {
                error = file_copy(&input, paths[i], NULL);
            }
            free(source);
        }
    }
    if (!error) {
        WireOutput json = {0};
        wire_raw(&json, "{\"name\":");
        wire_string(&json, build->manifest.name);
        wire_raw(&json, ",\"id\":");
        wire_string(&json, build->manifest.id);
        if (target == PUBLISH_WEB_WASM64) {
            wire_raw(&json, ",\"target\":");
            wire_string(&json, text_from_cstr(publish_target_name(target)));
        }
        wire_raw(&json, "}\n");
        Text bytes = json.builder.string ? string_text(json.builder.string) : (Text){0};
        error = json.failed ? ENOMEM : file_replace_bytes(paths[METADATA], (const uint8_t *)bytes.data, bytes.length);
        string_builder_destroy(&json.builder);
    }
    if (!error) {
        error = file_replace_bytes(paths[NOTICES], notices.data, notices.count);
    }
    bool ok = error ? fail(build, directory, strerror(error)) :
              write_pack(build, paths[PACK], target, false, notices.data, notices.count);
    if (ok) {
        ok = finish_output(build, directory, destination, paths[PAGE]);
    }
    for (size_t i = 0; i < PATH_COUNT; ++i) {
        if (!ok && paths[i]) {
            file_remove(paths[i]);
        }
        free(paths[i]);
    }
    if (!ok) {
        file_remove(directory);
    }
    free(notices.data);
    free(bin);
    free(player_bin);
    free(directory);
    free(destination);
    return ok;
}

static bool deliver(Build *build, PublishTarget target, const RuntimeBundle *runtime, bool automatic)
{
    if (publish_target_platform(target) == HOST_WEB) {
        return deliver_browser(build, target, runtime);
    }
    if (target == PUBLISH_MACOS_UNIVERSAL) {
        return deliver_macos(build, runtime);
    }
    char *destination = NULL;
    char *directory = reserve_output(build, publish_target_name(target), &destination);
    if (!directory) {
        return false;
    }
    bool windows = target == PUBLISH_WINDOWS_X64 || target == PUBLISH_WINDOWS_ARM64;
    char filename[110], sidecar[120], desktop_name[110], icon_name[110];
    snprintf(filename, sizeof filename, "game-%.*s%s", (int)build->manifest.id.length,
             build->manifest.id.data, windows ? ".exe" : "");
    snprintf(sidecar, sizeof sidecar, "%s.blpk", filename);
    snprintf(desktop_name, sizeof desktop_name, "%.*s.desktop", (int)build->manifest.id.length, build->manifest.id.data);
    snprintf(icon_name, sizeof icon_name, "%.*s.png", (int)build->manifest.id.length, build->manifest.id.data);
    char *desktop = windows ? NULL : path_combine(directory, text_from_cstr(desktop_name));
    char *icon = windows ? NULL : path_combine(directory, text_from_cstr(icon_name));
    char *launcher = path_combine(directory, text_from_cstr(filename));
    char *win_template = windows ? path_combine(directory, text_from_cstr(".blit-resource-player.exe")) : NULL;
    char *pack = path_combine(directory, text_from_cstr(sidecar));
    char *notices = path_combine(directory, text_from_cstr("LICENSES.txt"));
    char *native = build->backend == BACKEND_AOT ? path_combine(directory, text_from_cstr(BLIT_GAME_NATIVE)) : NULL;
    FileBytes combined = {0};
    bool ok = launcher && pack && notices && (build->backend != BACKEND_AOT || native) &&
              (windows ? win_template != NULL : desktop && icon) &&
              combine_notices(runtime, &combined);
    char *library_dir = NULL;
    if (!ok) {
        fail(build, directory, "cannot allocate artifact paths");
    }
    if (ok && native) {
        bool built;
        const char *error = aot_build(&build->check, &build->image, build->c_compiler, native, automatic, &built);
        if (error) {
            diagnostic_set(&build->diag, NULL, (Span){0}, "BL4101",
                           "%s: native build with '%s' for '%s': %s",
                           publish_target_name(target), build->c_compiler, native, error);
            ok = false;
        }
        if (ok && built) {
            ok = runtime_check_native(runtime, native, target, &build->diag);
        }
        if (ok && !built) {
            build->backend = BACKEND_JIT;
        }
    }
    if (ok) {
        ok = ship_libraries(build, runtime, directory, windows ? "" : "lib", &library_dir) &&
             write_pack(build, pack, target, false, combined.data, combined.count);
    }
    if (ok) {
        int error = file_replace_bytes(notices, combined.data, combined.count);
        ok = !error || fail(build, notices, strerror(error));
    }
    if (ok && !windows) {
        const char *error = publish_linux_metadata(&build->manifest, filename, desktop, icon, build->root);
        ok = !error || fail(build, directory, error);
    }
    if (ok && windows) {
        const char *error = publish_windows_resources(&build->manifest, runtime->player, win_template,
                                                      filename, build->root);
        ok = !error || fail(build, directory, error);
    }
    if (ok) {
        const char *error = game_package_launch(windows ? win_template : runtime->player, pack, launcher,
                                                build->settings->embedded, build->settings->encryption);
        ok = !error || fail(build, launcher, error);
    }
    if (win_template) {
        int error = file_remove(win_template);
        if (ok && error) {
            ok = fail(build, win_template, strerror(error));
        }
    }
    if (ok && build->settings->embedded) {
        int error = file_remove(pack);
        ok = !error || fail(build, pack, strerror(error));
    }
    if (ok) {
        ok = finish_output(build, directory, destination, launcher);
    }
    if (!ok) {
        if (launcher) {
            file_remove(launcher);
        }
        if (pack) {
            file_remove(pack);
        }
        if (notices) {
            file_remove(notices);
        }
        if (native) {
            file_remove(native);
        }
        if (desktop) {
            file_remove(desktop);
        }
        if (icon) {
            file_remove(icon);
        }
        discard_libraries(runtime, library_dir, !windows);
        file_remove(directory);
    }
    free(library_dir);
    free(win_template);
    free(icon);
    free(desktop);
    free(combined.data);
    free(launcher);
    free(pack);
    free(notices);
    free(native);
    free(directory);
    free(destination);
    return ok;
}

static void clear_compilation(Build *build)
{
    program_destroy(&build->check);
    program_destroy(&build->stage);
    program_destroy(&build->program);
    file_names_destroy(&build->files.assets);
    file_names_destroy(&build->files.scripts);
    free(build->image.data);
    build->image = (FileBytes){0};
    free(build->resolved_entry);
    build->resolved_entry = NULL;
}

static void build_destroy(Build *build)
{
    clear_compilation(build);
    archive_compression_cache_destroy(build->compression_cache);
    publish_manifest_destroy(&build->manifest);
    free(build->output);
    free(build->explicit_entry);
    free(build->config);
    free(build->root);
}

static bool output_directory(Build *build)
{
    int error = build->output ? 0 : publish_output_path(build->root, build->settings->output, &build->output);
    return !error || fail_path(build, build->settings->output, strerror(error));
}

static bool build_xpack(Build *build, BuildOptions options)
{
    if (!project_open(build, options)) {
        return false;
    }
    PublishManifest *manifest = &build->manifest;
    const PublishSettings *settings = build->settings = &manifest->settings;
    if (!resolve_entry(build, settings->entry) ||
        !publish_files_collect(build->root, settings, &build->files, &build->diag)) {
        return false;
    }
    if (!build->resolved_entry && (settings->scripts.count || build->files.scripts.count)) {
        Text entry = settings->scripts.count ? settings->scripts.data[0] :
                     text_from_cstr(build->files.scripts.data[0]);
        if (!resolve_entry(build, entry)) {
            return false;
        }
    }
    if ((build->resolved_entry && !compile_project(build, true)) || !output_directory(build)) {
        return false;
    }
    char *destination = NULL;
    char *directory = reserve_output(build, "xpack", &destination);
    if (!directory) {
        return false;
    }
    char name[110];
    snprintf(name, sizeof name, "pack-%.*s.xpack", (int)manifest->id.length, manifest->id.data);
    char *path = path_combine(directory, text_from_cstr(name));
    bool ok = path ? write_pack(build, path, PUBLISH_TARGET_COUNT, true, blit_license_notices, sizeof blit_license_notices) :
              fail(build, directory, "cannot allocate XPack path");
    if (ok) {
        ok = finish_output(build, directory, destination, path);
    }
    if (!ok) {
        if (path) {
            file_remove(path);
        }
        file_remove(directory);
    }
    free(path);
    free(directory);
    free(destination);
    return ok;
}

static bool linux_target(PublishTarget target)
{
    return target == PUBLISH_LINUX_X64 || target == PUBLISH_LINUX_ARM64;
}

static bool build_game_targets(Build *build, BuildOptions options, unsigned targets, PublishTarget host)
{
    if (!resolve_entry(build, build->settings->entry)) {
        return false;
    }
    if (options.backend == BACKEND_AOT && (!linux_target(host) || targets != (1u << host))) {
        return fail(build, build->root, "generated C publishing currently requires the local Linux target");
    }
    if (targets & ((1u << PUBLISH_WEB_WASM32) | (1u << PUBLISH_WEB_WASM64))) {
        if (options.backend == BACKEND_JIT) {
            return fail(build, build->root, "the browser target requires the VM backend");
        }
        if (build->settings->encryption) {
            return fail(build, build->root, "the browser target cannot load encrypted game packages");
        }
    }
    build->c_compiler = options.c_compiler ? options.c_compiler : "cc";
    RuntimeBundle runtimes[PUBLISH_TARGET_COUNT] = {0};
    bool ok = publish_files_collect(build->root, build->settings, &build->files, &build->diag) &&
              compile_project(build, false);
    for (PublishTarget target = 0; ok && target < PUBLISH_TARGET_COUNT; ++target) {
        if (targets & (1u << target)) {
            ok = runtime_bundle_find(target, build->settings->memory, build->manifest.console,
                                     build->check.scene_inspection ? BLIT_SCENE_INSPECTION_MARKER :
                                     build->check.string_addition ? BLIT_STRING_ADDITION_MARKER : NULL,
                                     &runtimes[target], &build->diag);
        }
    }
    if (ok) {
        ok = output_directory(build);
    }
    for (PublishTarget target = 0; ok && target < PUBLISH_TARGET_COUNT; ++target) {
        if (runtimes[target].player) {
            bool automatic = options.backend == BACKEND_AUTO;
            build->backend = options.backend;
            if (automatic) {
                build->backend = BACKEND_VM;
                if (linux_target(target)) {
                    build->backend = target == host ? BACKEND_AOT : BACKEND_JIT;
                }
            }
            ok = deliver(build, target, &runtimes[target], automatic);
        }
    }
    for (size_t i = 0; i < PUBLISH_TARGET_COUNT; ++i) {
        runtime_bundle_destroy(&runtimes[i]);
    }
    return ok;
}

static bool build_game(Build *build, BuildOptions options)
{
    if (!project_open(build, options)) {
        return false;
    }
    PublishTarget host = publish_host_target();
    const PublishManifest *manifest = &build->manifest;
    if (options.target == PUBLISH_TARGET_COUNT && (options.profile || manifest->profile_count)) {
        if (!options.profile) {
            unsigned selected[2] = {0};
            for (size_t i = 0; i < manifest->profile_count; ++i) {
                const PublishProfile *profile = &manifest->profiles[i];
                unsigned bit = 1u << profile->target;
                if (selected[profile->settings.debug] & bit) {
                    return fail(build, build->config,
                                "profiles share an output directory; select one with --profile");
                }
                selected[profile->settings.debug] |= bit;
            }
        }
        Text name = options.profile ? text_from_cstr(options.profile) : (Text){0};
        bool found = false;
        for (size_t i = 0; i < manifest->profile_count; ++i) {
            const PublishProfile *profile = &manifest->profiles[i];
            if (options.profile && !text_equal(name, profile->name)) {
                continue;
            }
            found = true;
            build->profile = profile;
            build->settings = &profile->settings;
            if (!build_game_targets(build, options, 1u << profile->target, host)) {
                return false;
            }
            clear_compilation(build);
        }
        return found || fail(build, options.profile, "publishing profile not found");
    }
    unsigned targets = options.target != PUBLISH_TARGET_COUNT ? 1u << options.target : manifest->targets;
    if (!targets && host == PUBLISH_TARGET_COUNT) {
        return fail(build, build->root, "select a supported target with --target");
    }
    build->settings = &manifest->settings;
    return build_game_targets(build, options, targets ? targets : 1u << host, host);
}

int publish_build(int argc, char **argv)
{
    BuildOptions options = {.target = PUBLISH_TARGET_COUNT};
    for (int i = 0; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0) {
            return usage(stdout, EXIT_SUCCESS);
        }
        if (strcmp(arg, "--xpack") == 0 && !options.xpack) {
            options.xpack = true;
        } else if (strcmp(arg, "--project") == 0 && !options.project && i + 1 < argc) {
            options.project = argv[++i];
        } else if (strcmp(arg, "--backend") == 0 && i + 1 < argc) {
            const char *backend = argv[++i];
            if (strcmp(backend, "auto") == 0) {
                options.backend = BACKEND_AUTO;
            } else if (strcmp(backend, "vm") == 0) {
                options.backend = BACKEND_VM;
            } else if (strcmp(backend, "jit") == 0) {
                options.backend = BACKEND_JIT;
            } else if (strcmp(backend, "aot") == 0) {
                options.backend = BACKEND_AOT;
            } else {
                return usage(stderr, 2);
            }
        } else if (strcmp(arg, "--cc") == 0 && !options.c_compiler && i + 1 < argc) {
            options.c_compiler = argv[++i];
        } else if (strcmp(arg, "--profile") == 0 && !options.profile && i + 1 < argc) {
            options.profile = argv[++i];
        } else if (strcmp(arg, "--target") == 0 && options.target == PUBLISH_TARGET_COUNT && i + 1 < argc) {
            options.target = publish_target_parse(text_from_cstr(argv[++i]));
            if (options.target == PUBLISH_TARGET_COUNT) {
                fprintf(stderr, "error[BL4101]: unknown publishing target '%s'\n", argv[i]);
                return 2;
            }
        } else if (arg[0] != '-' && !options.entry) {
            options.entry = arg;
        } else {
            return usage(stderr, 2);
        }
    }
    if (options.profile && options.target != PUBLISH_TARGET_COUNT) {
        fputs("error[BL4101]: --profile and --target are mutually exclusive\n", stderr);
        return 2;
    }
    if (options.xpack && (options.entry || options.project || options.target != PUBLISH_TARGET_COUNT ||
                          options.profile || (options.backend != BACKEND_AUTO && options.backend != BACKEND_VM))) {
        fputs("error[BL4101]: XPack code uses the manifest entry and portable bytecode\n", stderr);
        return 2;
    }
    if (options.c_compiler && (options.xpack || (options.backend != BACKEND_AUTO && options.backend != BACKEND_AOT))) {
        return usage(stderr, 2);
    }
    Build build = {.compression_cache = archive_compression_cache_create()};
    bool ok = options.xpack ? build_xpack(&build, options) : build_game(&build, options);
    diagnostic_print(stderr, &build.diag);
    build_destroy(&build);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
