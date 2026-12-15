#include "vm.h"
#include "crash_report.h"
#include "game_package.h"
#include "native_dialog.h"
#include "paths.h"
#include "platform.h"
#include "program_image.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static int usage(FILE *out, int status)
{
    fputs("Usage: blit-player [--root PROJECT] [--jit|--no-jit] [--virtual-time] [--diagnostics=json]\n"
          "                   [--debug-memory] [--crash-report FILE] --bytecode FILE.blc [-- ARGS...]\n", out);
    return status;
}

static int play_image(const FileBytes *image, const char *root, const char *report, VmOptions options)
{
    Diagnostic diag = {0};
    Program program = {0};
    bool ready = program_image_read(&program, image, root, &diag);
    options.debug_memory |= program.debug_info;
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
    program_destroy(&program);
    return status;
}

static int run_image(const char *path, const char *root, const char *report, VmOptions options)
{
    char *absolute = path_real(path, false);
    char *directory = absolute ? path_directory(absolute) : NULL;
    FileStream input = {0};
    FileBytes image = {0};
    int failure = absolute && directory ? file_open(absolute, FILE_MODE_READ, &input) : ENOENT;
    if (!failure) {
        failure = file_read(&input, BLIT_IMAGE_LIMIT, true, &image);
        int close_failure = file_close(&input);
        if (!failure) {
            failure = close_failure;
        }
    }
    int status = EXIT_FAILURE;
    if (failure) {
        Diagnostic diag = {0};
        diagnostic_set(&diag, NULL, (Span){0}, "BL4002", "cannot read '%s': %s", path, strerror(failure));
        diagnostic_write(stderr, options.diagnostics, &diag, NULL, 0);
    } else {
        status = play_image(&image, root ? root : directory, report, options);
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

static int run_package(Archive *archive, const char *root, size_t argc, char **argv)
{
    bool notices = argc == 1 && strcmp(argv[0], "--blit-notices") == 0;
    if (argc && strcmp(argv[0], "--") == 0) {
        --argc;
        ++argv;
    }
    Text name = text_from_cstr(notices ? BLIT_GAME_NOTICES : BLIT_GAME_PROGRAM);
    FileInfo info;
    if (!archive_info(archive, name, &info) || info.kind != FILE_REGULAR ||
        info.size <= 0 || info.size > (int64_t)BLIT_IMAGE_LIMIT) {
        return package_failure("game archive is missing its compiled program or notices");
    }
    FileBytes bytes = {0};
    const char *error = archive_read(archive, name, 0, (size_t)info.size, false, &bytes);
    int status;
    if (error) {
        status = package_failure(error);
    } else if (notices) {
        status = fwrite(bytes.data, 1, bytes.count, stdout) == bytes.count && !fflush(stdout) ?
                 EXIT_SUCCESS : package_failure("cannot write game notices");
    } else {
        VmOptions options = {.base_archive = archive, .argument_count = argc, .arguments = argv,
                             .diagnostics = {.color = diagnostic_terminal_color(stderr)}};
        status = play_image(&bytes, root, NULL, options);
    }
    free(bytes.data);
    return status;
}

int blit_cli(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], BLIT_DIALOG_ARGUMENT) == 0) {
        return dialog_host(argc - 2, argv + 2);
    }
    Archive *archive = NULL;
    char *game_root = NULL;
    char *self = platform_executable();
    char *executable = self ? path_real(self, false) : NULL;
    free(self);
    const char *error = executable ? game_package_open(executable, &archive, &game_root) : NULL;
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
    const char *image = NULL, *root = NULL, *report = NULL;
    VmOptions options = {.diagnostics = {.color = diagnostic_terminal_color(stderr)}};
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
        } else if (strcmp(arg, "--debug-memory") == 0) {
            options.debug_memory = true;
        } else if (strcmp(arg, "--jit") == 0 || strcmp(arg, "--no-jit") == 0) {
            options.jit = strcmp(arg, "--jit") == 0;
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
    return image ? run_image(image, root, report, options) : usage(stderr, 2);
}
