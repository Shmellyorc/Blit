#include "vm.h"
#include "crash_report.h"
#include "test_runner.h"
#include "native_dialog.h"
#include "project_init.h"
#include "project_manifest.h"
#include "publish_manifest.h"
#include "publish_build.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE *stream)
{
    fputs("Usage: blit [OPTIONS] [--] FILE.bl [-- ARGS...]\n"
          "       blit test [--filter TEXT] [--json] [--root PROJECT] [--replay-input FILE] [FILE.bl|DIRECTORY]\n"
          "       blit new DIRECTORY\n"
          "       blit init [DIRECTORY]\n"
          "       blit migrate [DIRECTORY]\n"
          "       blit build [ENTRY.bl] [--project DIRECTORY|MANIFEST] [--target TARGET | --profile NAME]\n"
          "       blit build --xpack\n"
          "       blit --help\n"
          "\n"
          "  --root PROJECT   Set the project root for imports.\n"
          "  --check          Compile and validate the source without executing it.\n"
          "  --virtual-time   Advance the headless scheduler's clock without sleeping.\n"
          "  --record-input FILE   Capture keyboard, pointer and committed text by input frame.\n"
          "  --replay-input FILE   Apply a recorded input trace in place of live game input.\n"
          "  --debug-memory   Record allocation and free locations.\n"
          "  --jit            Request MIR for supported functions (selected automatically by default).\n"
          "  --no-jit         Run using the bytecode interpreter.\n"
          "  --diagnostics=text|json  Select the format of diagnostics on stderr.\n"
          "  --crash-report PATH     Record abnormal termination in a new file.\n"
          "  --color=auto|never|always  Set the color policy for text diagnostics.\n", stream);
}

int blit_cli(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], BLIT_DIALOG_ARGUMENT) == 0) {
        return dialog_host(argc - 2, argv + 2);
    }
    if (argc > 1 && strcmp(argv[1], "test") == 0) {
        return run_tests(argc - 2, argv + 2);
    }
    if (argc > 1 && (strcmp(argv[1], "new") == 0 || strcmp(argv[1], "init") == 0)) {
        return init_project(argc - 1, argv + 1);
    }
    if (argc > 1 && strcmp(argv[1], "build") == 0) {
        return publish_build(argc - 2, argv + 2);
    }
    if (argc > 1 && strcmp(argv[1], "migrate") == 0) {
        return migrate_project(argc - 2, argv + 2);
    }
    bool check = false;
    VmOptions vm = {.jit = true};
    vm.diagnostics.color = diagnostic_terminal_color(stderr);
    bool options = true;
    const char *entry = NULL;
    const char *root = NULL;
    const char *report = NULL;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (options && strcmp(arg, "--help") == 0) {
            usage(stdout);
            return EXIT_SUCCESS;
        }
        if (options && strcmp(arg, "--") == 0) {
            options = false;
            if (entry) {
                vm.argument_count = (size_t)(argc - i - 1);
                vm.arguments = argv + i + 1;
                break;
            }
        } else if (options && strcmp(arg, "--check") == 0) {
            check = true;
        } else if (options && strcmp(arg, "--virtual-time") == 0) {
            vm.virtual_time = true;
        } else if (options && !vm.record_input && !vm.replay_input && i + 1 < argc && strcmp(arg, "--record-input") == 0) {
            vm.record_input = argv[++i];
        } else if (options && !vm.record_input && !vm.replay_input && i + 1 < argc && strcmp(arg, "--replay-input") == 0) {
            vm.replay_input = argv[++i];
        } else if (options && strcmp(arg, "--debug-memory") == 0) {
            vm.debug_memory = true;
        } else if (options && (strcmp(arg, "--jit") == 0 || strcmp(arg, "--no-jit") == 0)) {
            vm.jit = strcmp(arg, "--jit") == 0;
        } else if (options && strcmp(arg, "--diagnostics=json") == 0) {
            vm.diagnostics.json = true;
        } else if (options && strcmp(arg, "--diagnostics=text") == 0) {
            vm.diagnostics.json = false;
        } else if (options && strcmp(arg, "--color=always") == 0) {
            vm.diagnostics.color = true;
        } else if (options && strcmp(arg, "--color=never") == 0) {
            vm.diagnostics.color = false;
        } else if (options && strcmp(arg, "--color=auto") == 0) {
            vm.diagnostics.color = diagnostic_terminal_color(stderr);
        } else if (options && strcmp(arg, "--crash-report") == 0 && !report && i + 1 < argc) {
            report = argv[++i];
        } else if (options && strcmp(arg, "--root") == 0 && !root && i + 1 < argc) {
            root = argv[++i];
        } else if (!options && entry) {
            vm.argument_count = (size_t)(argc - i);
            vm.arguments = argv + i;
            break;
        } else if ((options && arg[0] == '-') || entry) {
            usage(stderr);
            return 2;
        } else {
            entry = arg;
        }
    }
    if (!entry) {
        usage(stderr);
        return 2;
    }
    Program program = {.collect_import_errors = true};
    Diagnostic diag = {0};
    char *manifest_path = NULL, *discovered_root = NULL;
    PublishManifest manifest = {0};
    bool ok = true;
    // Check-only compilation and explicit roots never read project configuration.
    if (!root && !check) {
        char *script = path_real(entry, false);
        char *directory = script ? path_directory(script) : NULL;
        int found = directory ? project_manifest_find(directory, &manifest_path) : ENOENT;
        if (!found) {
            discovered_root = path_directory(manifest_path);
            ok = discovered_root && publish_manifest_load(&manifest, manifest_path, path_basename(discovered_root),
                                                          false, &diag);
            if (!discovered_root) found = ENOMEM;
            root = discovered_root;
        }
        if (found && found != ENOENT) {
            diagnostic_set(&diag, NULL, (Span){0}, "BL4101", "cannot read project manifest '%s': %s",
                           manifest_path ? manifest_path : directory, strerror(found));
            ok = false;
        }
        free(directory);
        free(script);
    }
    ok = ok && program_load(&program, entry, root, &diag) && program_compile(&program, &diag);
    int status = ok ? EXIT_SUCCESS : EXIT_FAILURE;
    for (size_t i = 0; i < program.warnings.count; ++i) {
        diagnostic_write(stderr, vm.diagnostics, &program.warnings.data[i], NULL, 0);
    }
    if (!ok) {
        for (size_t i = 0; i < program.import_errors.count; ++i) {
            diagnostic_write(stderr, vm.diagnostics, &program.import_errors.data[i], NULL, 0);
        }
        diagnostic_write(stderr, vm.diagnostics, &diag, NULL, 0);
    } else if (!check) {
        const char *error = report ? crash_report_begin(report) : NULL;
        if (error) {
            diagnostic_set(&diag, NULL, (Span){0}, "BL6003", "cannot open crash report '%s': %s", report, error);
            diagnostic_write(stderr, vm.diagnostics, &diag, NULL, 0);
            status = EXIT_FAILURE;
            goto done;
        }
        vm.crash_report = report != NULL;
        status = vm_run_source(&program, stdout, stderr, &vm);
        if (fflush(stdout) != 0 && status == EXIT_SUCCESS) {
            diagnostic_set(&diag, NULL, (Span){0}, "BL5001", "failed to flush script output");
            diagnostic_write(stderr, vm.diagnostics, &diag, NULL, 0);
            status = EXIT_FAILURE;
        }
        if (vm.crash_report && !crash_report_finish(status)) {
            diag = (Diagnostic){0};
            diagnostic_set(&diag, NULL, (Span){0}, "BL6003", "could not finish crash report '%s'", report);
            diagnostic_write(stderr, vm.diagnostics, &diag, NULL, 0);
            status = EXIT_FAILURE;
        }
    }
done:
    program_destroy(&program);
    publish_manifest_destroy(&manifest);
    free(discovered_root);
    free(manifest_path);
    return status;
}
