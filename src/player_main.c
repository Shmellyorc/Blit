#include "vm.h"
#include "aot.h"
#include "crash_report.h"
#include "game_package.h"
#include "native_dialog.h"
#include "paths.h"
#include "platform.h"
#include "program_image.h"
#include "wire.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef __EMSCRIPTEN__
#include <unicode/udata.h>
#endif

static void image_error_path(Diagnostic *diag, const char *path)
{
    if (diag->code && strcmp(diag->code, "BL4002") == 0) {
        char reason[sizeof diag->message];
        memcpy(reason, diag->message, strlen(diag->message) + 1);
        path_format_error(diag->message, sizeof diag->message, text_from_cstr(path), reason);
    }
}

static int usage(FILE *out, int status)
{
    fputs(BLIT_STRING_ADDITION_MARKER "\n" BLIT_SCENE_INSPECTION_MARKER "\n"
          "Usage: blit-player [--root PROJECT] [--jit|--no-jit|--aot MODULE] [--virtual-time] [--diagnostics=json]\n"
          "                   [--debug-memory] [--crash-report FILE] [--record-input FILE | --replay-input FILE]\n"
          "                   --bytecode FILE.blc [-- ARGS...]\n", out);
    return status;
}

#ifdef __EMSCRIPTEN__
typedef struct {
    Program program;
    VmOptions options;
    Arena storage;
} BrowserProgram;

static int finish_browser_program(void *context, int status)
{
    BrowserProgram *game = context;
    if (fflush(stdout) && status == EXIT_SUCCESS) {
        fputs("error[BL5001]: failed to flush game output\n", stderr);
        status = EXIT_FAILURE;
    }
    program_destroy(&game->program);
    archive_release(game->options.base_archive);
    arena_destroy(&game->storage);
    free(game);
    return status;
}

static char *copy_browser_text(Arena *storage, Text text)
{
    char *copy = arena_alloc(storage, text.length + 1);
    if (copy) {
        memcpy(copy, text.data, text.length);
        copy[text.length] = '\0';
    }
    return copy;
}

static bool copy_browser_options(BrowserProgram *game, VmOptions options)
{
    game->options = options;
    archive_retain(game->options.base_archive);
    if (options.argument_count) {
        char **arguments = arena_alloc(&game->storage, options.argument_count * sizeof *arguments);
        if (!arguments) {
            return false;
        }
        for (size_t i = 0; i < options.argument_count; ++i) {
            arguments[i] = copy_browser_text(&game->storage, text_from_cstr(options.arguments[i]));
            if (!arguments[i]) {
                return false;
            }
        }
        game->options.arguments = arguments;
    }
    if (options.features.count) {
        Text *tags = arena_alloc(&game->storage, options.features.count * sizeof *tags);
        if (!tags) {
            return false;
        }
        for (size_t i = 0; i < options.features.count; ++i) {
            Text tag = options.features.data[i];
            tags[i] = (Text){copy_browser_text(&game->storage, tag), tag.length};
            if (!tags[i].data) {
                return false;
            }
        }
        game->options.features.data = tags;
    }
    return true;
}

static int play_browser_image(const FileBytes *image, const char *root, VmOptions options)
{
    Diagnostic diag = {0};
    BrowserProgram *game = calloc(1, sizeof *game);
    if (!game || !copy_browser_options(game, options)) {
        diagnostic_set(&diag, NULL, (Span){0}, "BL0001", "out of memory");
    } else if (program_image_read(&game->program, image, root, false, &diag)) {
        game->options.debug_memory |= game->program.debug_info;
        bool deferred;
        int status = vm_run_browser(&game->program, stdout, stderr, &game->options,
                                    finish_browser_program, game, &deferred);
        return deferred ? status : finish_browser_program(game, status);
    } else {
        image_error_path(&diag, BLIT_GAME_PROGRAM);
    }
    diagnostic_write(stderr, options.diagnostics, &diag, NULL, 0);
    return game ? finish_browser_program(game, EXIT_FAILURE) : EXIT_FAILURE;
}
#endif

static int play_image(const FileBytes *image, const char *path, const char *root, const char *report,
                      const char *native, VmOptions options)
{
#ifdef __EMSCRIPTEN__
    if (options.base_archive && !report && !native && !options.record_input && !options.replay_input) {
        return play_browser_image(image, root, options);
    }
#endif
    Diagnostic diag = {0};
    Program program = {0};
    bool ready = program_image_read(&program, image, root, false, &diag);
    if (!ready) {
        image_error_path(&diag, path);
    }
    options.debug_memory |= program.debug_info;
    AotModule aot = {0};
    if (ready && native) {
        const char *error = aot_open(&aot, native, &program, image);
        if (error) {
            diagnostic_set(&diag, NULL, (Span){0}, "BL4101", "%s: %s", native, error);
            ready = false;
        } else {
            options.aot = aot.module;
        }
    }
    if (ready && report) {
        const char *error = crash_report_begin(report);
        if (error) {
            diagnostic_set(&diag, NULL, (Span){0}, "BL6003", "cannot open crash report '%s': %s", report, error);
            ready = false;
        } else {
            options.crash_report = true;
        }
    }
    int status = EXIT_FAILURE;
    if (ready) {
        status = vm_run(&program, stdout, stderr, &options);
        if (fflush(stdout) && status == EXIT_SUCCESS) {
            diagnostic_set(&diag, NULL, (Span){0}, "BL5001", "failed to flush game output");
            status = EXIT_FAILURE;
        }
        if (options.crash_report && !crash_report_finish(status)) {
            diagnostic_set(&diag, NULL, (Span){0}, "BL6003", "could not finish crash report '%s'", report);
            status = EXIT_FAILURE;
        }
    }
    diagnostic_write(stderr, options.diagnostics, &diag, NULL, 0);
    aot_close(&aot);
    program_destroy(&program);
    return status;
}

static int run_image(const char *path, const char *root, const char *report, const char *native, VmOptions options)
{
    char *absolute = path_real(path, false);
    char *directory = absolute ? path_directory(absolute) : NULL;
    FileBytes image = {0};
    int failure = absolute && directory ? program_image_read_file(absolute, &image) : ENOENT;
    int status = EXIT_FAILURE;
    if (failure) {
        Diagnostic diag = {0};
        Text suffix = path_diagnostic_suffix(text_from_cstr(path), 320);
        diagnostic_set(&diag, NULL, (Span){0}, "BL4002", "cannot read '%s%s': %s",
                       suffix.data == path ? "" : "...", suffix.data, strerror(failure));
        diagnostic_write(stderr, options.diagnostics, &diag, NULL, 0);
    } else {
        status = play_image(&image, path, root ? root : directory, report, native, options);
    }
    free(image.data);
    free(absolute);
    free(directory);
    return status;
}

static int package_failure(const char *error)
{
    fprintf(stderr, "error[BL4101]: %s\n", error);
    return EXIT_FAILURE;
}

static int package_file_failure(const char *path, const char *error)
{
    char message[512];
    return package_failure(path_format_error(message, sizeof message, text_from_cstr(path), error));
}

#ifdef __EMSCRIPTEN__
static const char *load_browser_unicode(void)
{
    // ICU borrows the data for the lifetime of the runtime.
    static FileBytes data;
    if (data.data) {
        return NULL;
    }
    const char *path = "/blit-unicode.dat";
    FileStream file = {0};
    int error = file_open(path, FILE_MODE_READ, &file);
    if (!error) {
        error = file_read(&file, 64 * 1024 * 1024, true, &data);
        file_close(&file);
    }
    if (error || data.count == 0) {
        free(data.data);
        data = (FileBytes){0};
        return "cannot load the browser Unicode data";
    }
    UErrorCode status = U_ZERO_ERROR;
    udata_setCommonData(data.data, &status);
    if (U_FAILURE(status)) {
        free(data.data);
        data = (FileBytes){0};
        return u_errorName(status);
    }
    file_remove(path);
    return NULL;
}
#endif

static int run_package(Archive *archive, const char *root, size_t argc, char **argv)
{
    bool notices = argc == 1 && strcmp(argv[0], "--blit-notices") == 0;
    bool use_vm = argc && strcmp(argv[0], "--blit-vm") == 0;
    if (use_vm) {
        --argc;
        ++argv;
    }
    const char *record = NULL, *replay = NULL, *report = NULL;
    bool virtual_time = false;
    while (argc) {
        const char **choice = NULL;
        if (!virtual_time && strcmp(argv[0], "--blit-virtual-time") == 0) {
            virtual_time = true;
            --argc;
            ++argv;
            continue;
        } else if (!report && strcmp(argv[0], "--blit-crash-report") == 0) {
            choice = &report;
        } else if (!record && !replay && strcmp(argv[0], "--blit-record-input") == 0) {
            choice = &record;
        } else if (!record && !replay && strcmp(argv[0], "--blit-replay-input") == 0) {
            choice = &replay;
        } else {
            break;
        }
        if (argc < 2) {
            return package_failure("player option requires a file path");
        }
        *choice = argv[1];
        argc -= 2;
        argv += 2;
    }
    if (argc && strcmp(argv[0], "--") == 0) {
        --argc;
        ++argv;
    }
    Text name = text_from_cstr(notices ? BLIT_GAME_NOTICES : BLIT_GAME_PROGRAM);
    FileInfo info;
    if (!archive_info(archive, name, &info) || info.kind != FILE_REGULAR ||
        info.size <= 0 || info.size > (int64_t)BLIT_IMAGE_LIMIT) {
        return package_file_failure(name.data, "game archive is missing its compiled program or notices");
    }
    FileBytes bytes = {0};
    const char *error = archive_read(archive, name, 0, (size_t)info.size, false, &bytes);
    int status;
    if (error) {
        status = package_file_failure(name.data, error);
    } else if (notices) {
        status = fwrite(bytes.data, 1, bytes.count, stdout) == bytes.count && !fflush(stdout) ?
                 EXIT_SUCCESS : package_failure("cannot write game notices");
    } else {
        VmOptions options = {.base_archive = archive, .argument_count = argc, .arguments = argv,
                             .record_input = record, .replay_input = replay, .virtual_time = virtual_time || replay != NULL,
                             .diagnostics = {.color = platform_id() != HOST_WEB && diagnostic_terminal_color(stderr)}};
        Arena feature_storage = {0};
        Heap metadata_heap = {0};
        if (archive_info(archive, text_from_cstr(BLIT_GAME_MANIFEST), &info)) {
            Value metadata;
            error = game_package_manifest(archive, &metadata_heap, &metadata);
            if (!error) {
                error = feature_tags_read(&metadata_heap, &feature_storage, wire_get(&metadata_heap, metadata, "tags"),
                                          platform_id(), true, &options.features);
            }
        }
        char *native = NULL;
        const char *origin = BLIT_GAME_MANIFEST;
        Text member = text_from_cstr(BLIT_GAME_BACKEND);
        if (!error && !use_vm && !report && archive_info(archive, member, &info)) {
            origin = BLIT_GAME_BACKEND;
            FileBytes backend = {0};
            error = info.kind == FILE_REGULAR && info.size == 3 ? archive_read(archive, member, 0, 3, false, &backend) :
                    "invalid game backend selection";
            if (!error && !memcmp(backend.data, "jit", 3)) {
                options.jit = true;
            } else if (!error && !memcmp(backend.data, "aot", 3)) {
                native = path_combine(root, text_from_cstr(BLIT_GAME_NATIVE));
                if (!native) {
                    error = "cannot locate the native C module";
                }
            } else if (!error) {
                error = "invalid game backend selection";
            }
            free(backend.data);
        }
        status = error ? package_file_failure(origin, error) :
                 play_image(&bytes, BLIT_GAME_PROGRAM, root, report, native, options);
        free(native);
        heap_destroy(&metadata_heap);
        arena_destroy(&feature_storage);
    }
    free(bytes.data);
    return status;
}

int blit_cli(int argc, char **argv)
{
#ifdef __EMSCRIPTEN__
    if (argc > 1 && strcmp(argv[1], "--package") == 0) {
        const char *unicode_error = load_browser_unicode();
        if (unicode_error) {
            return package_file_failure("/blit-unicode.dat", unicode_error);
        }
        FileStream input = {0};
        int opened = file_open("/game.blpk", FILE_MODE_READ, &input);
        if (opened) {
            return package_file_failure("/game.blpk", strerror(opened));
        }
        Archive *browser_archive = NULL;
        const char *archive_error = archive_open(&input, NULL, &browser_archive);
        file_close(&input);
        if (archive_error) {
            return package_file_failure("/game.blpk", archive_error);
        }
        int result = run_package(browser_archive, ".", (size_t)(argc - 2), argv + 2);
        archive_release(browser_archive);
        return result;
    }
#endif
    if (argc > 1 && strcmp(argv[1], BLIT_DIALOG_ARGUMENT) == 0) {
        return dialog_host(argc - 2, argv + 2);
    }
    Archive *archive = NULL;
    char *game_root = NULL;
    char *self = platform_executable();
    char *executable = self ? path_real(self, false) : NULL;
    free(self);
    char message[512];
    const char *error = executable ? game_package_open(executable, &archive, &game_root, message, sizeof message) : NULL;
    free(executable);
    if (error) {
        return package_failure(error);
    }
    if (archive) {
        int status = run_package(archive, game_root, (size_t)(argc - 1), argv + 1);
        archive_release(archive);
        free(game_root);
        return status;
    }
    const char *image = NULL, *root = NULL, *report = NULL, *native = NULL;
    VmOptions options = {.jit = true, .diagnostics = {.color = diagnostic_terminal_color(stderr)}};
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0) {
            return usage(stdout, EXIT_SUCCESS);
        }
        if (strcmp(arg, "--bytecode") == 0 && !image && i + 1 < argc) {
            image = argv[++i];
        } else if (strcmp(arg, "--root") == 0 && !root && i + 1 < argc) {
            root = argv[++i];
        } else if (strcmp(arg, "--crash-report") == 0 && !report && i + 1 < argc) {
            report = argv[++i];
        } else if (strcmp(arg, "--virtual-time") == 0) {
            options.virtual_time = true;
        } else if (!options.record_input && !options.replay_input && i + 1 < argc && strcmp(arg, "--record-input") == 0) {
            options.record_input = argv[++i];
        } else if (!options.record_input && !options.replay_input && i + 1 < argc && strcmp(arg, "--replay-input") == 0) {
            options.replay_input = argv[++i];
        } else if (strcmp(arg, "--debug-memory") == 0) {
            options.debug_memory = true;
        } else if (strcmp(arg, "--jit") == 0 || strcmp(arg, "--no-jit") == 0) {
            options.jit = strcmp(arg, "--jit") == 0;
            native = NULL;
        } else if (strcmp(arg, "--aot") == 0 && i + 1 < argc) {
            native = argv[++i];
            options.jit = false;
        } else if (strcmp(arg, "--diagnostics=json") == 0) {
            options.diagnostics.json = true;
        } else if (strcmp(arg, "--") == 0) {
            options.argument_count = (size_t)(argc - i - 1);
            options.arguments = argv + i + 1;
            break;
        } else {
            return usage(stderr, 2);
        }
    }
    return image ? run_image(image, root, report, native, options) : usage(stderr, 2);
}
