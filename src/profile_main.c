#include "profiler.h"
#include "aot.h"
#include "paths.h"
#include "vm.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static int usage(FILE *out, int status)
{
    fputs("Usage: blitprof [--gpu] [--jit|--no-jit] [--virtual-time] [--root PROJECT] [--warmup N] [--samples N]\n"
          "                [--output REPORT.json] [--replay-input FILE] FILE.bl [-- ARGS...]\n"
          "       blitprof [OPTIONS] [--aot MODULE] --bytecode FILE.blc [-- ARGS...]\n"
          "\n"
          "Run a script and write measured timings and counters as JSON.\n"
          "Use --gpu to measure GPU submission completion through SDL fences.\n"
          "Use --warmup to skip initial frame samples and --samples to cap retained samples.\n"
          "With no output path, write the report to standard error.\n", out);
    return status;
}

static bool parse_count(const char *text, size_t limit, size_t *count)
{
    if (text[0] < '0' || text[0] > '9') {
        return false;
    }
    char *end;
    errno = 0;
    unsigned long long number = strtoull(text, &end, 10);
    if (errno || *end || number > limit) {
        return false;
    }
    *count = (size_t)number;
    return true;
}

static bool load_program(Program *program, Diagnostic *diag, AotModule *aot, const char *entry, const char *root,
                         bool bytecode, const char *native)
{
    if (!bytecode) {
        return program_load(program, entry, root, diag) && program_compile(program, diag);
    }
    FileBytes image = {0};
    char *directory = root ? NULL : path_directory(entry);
    int failure = program_image_read_file(entry, &image);
    if (failure) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4002", "cannot read '%s': %s", entry, strerror(failure));
    }
    bool loaded = !failure && program_image_read(program, &image, root ? root : directory, false, diag);
    if (loaded && native) {
        const char *error = aot_open(aot, native, program, &image);
        if (error) {
            diagnostic_set(diag, NULL, (Span){0}, "BL4101", "%s: %s", native, error);
            loaded = false;
        }
    }
    free(directory);
    free(image.data);
    return loaded;
}

static int run_profile(const char *entry, const char *root, const char *output, bool bytecode, const char *native,
                       size_t warmup, size_t samples, bool gpu, VmOptions options)
{
    Program program = {0};
    Diagnostic diag = {0};
    AotModule aot = {0};
    bool loaded = load_program(&program, &diag, &aot, entry, root, bytecode, native);
    for (size_t i = 0; i < program.warnings.count; ++i) {
        diagnostic_print(stderr, &program.warnings.data[i]);
    }
    if (!loaded) {
        diagnostic_print(stderr, &diag);
        program_destroy(&program);
        aot_close(&aot);
        return EXIT_FAILURE;
    }

    StagedFile staged = {0};
    char *absolute = NULL;
    if (output) {
        absolute = path_real(output, false);
        char *program_path = bytecode ? path_real(entry, false) : NULL;
        char *native_path = native ? path_real(native, false) : NULL;
        bool separate = !absolute || ((!program_path || strcmp(absolute, program_path) != 0) &&
                                      (!native_path || strcmp(absolute, native_path) != 0));
        free(program_path);
        free(native_path);
        if (!separate) {
            fputs("profile output must be separate from the program image and native module\n", stderr);
            free(absolute);
            program_destroy(&program);
            aot_close(&aot);
            return EXIT_FAILURE;
        }
        if (absolute) {
            for (const Module *module = program.modules; module; module = module->next) {
                if (strcmp(module->source.path, absolute) == 0) {
                    fputs("profile output must be separate from the program source\n", stderr);
                    free(absolute);
                    program_destroy(&program);
                    aot_close(&aot);
                    return EXIT_FAILURE;
                }
            }
        }
        int error = file_stage(output, &staged);
        if (error) {
            fprintf(stderr, "cannot stage profile report '%s': %s\n", output, strerror(error));
            free(absolute);
            program_destroy(&program);
            aot_close(&aot);
            return EXIT_FAILURE;
        }
    }
    free(absolute);

    Profiler profile;
    if (!profiler_init(&profile, warmup, samples, gpu)) {
        fputs("cannot initialize profiling counters or the wall clock\n", stderr);
        file_discard(&staged);
        program_destroy(&program);
        aot_close(&aot);
        return EXIT_FAILURE;
    }
    options.profile = &profile;
    options.aot = aot.module;
    int status = bytecode ? vm_run(&program, stdout, stderr, &options) : vm_run_source(&program, stdout, stderr, &options);
    profiler_finish(&profile);
    if (fflush(stdout) != 0 && status == EXIT_SUCCESS) {
        status = EXIT_FAILURE;
    }
    bool written = profiler_write(output ? staged.file.stream : stderr, &profile, status);
    if (written && output) {
        written = file_commit(&staged, output) == 0;
    }
    file_discard(&staged);
    if (!written || !profile.complete) {
        fputs(written ? "profiling data is incomplete\n" : "cannot write the profile report\n", stderr);
        status = EXIT_FAILURE;
    }
    profiler_destroy(&profile);
    program_destroy(&program);
    aot_close(&aot);
    return status;
}

int blit_cli(int argc, char **argv)
{
    const char *entry = NULL;
    const char *root = NULL;
    const char *output = NULL;
    const char *native = NULL;
    size_t warmup = 0, samples = 4096;
    bool gpu = false, bytecode = false;
    bool parsing = true;
    VmOptions options = {.jit = true};
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (parsing && strcmp(arg, "--help") == 0) {
            return usage(stdout, EXIT_SUCCESS);
        }
        if (parsing && strcmp(arg, "--") == 0) {
            parsing = false;
            if (entry) {
                options.argument_count = (size_t)(argc - i - 1);
                options.arguments = argv + i + 1;
                break;
            }
        } else if (parsing && strcmp(arg, "--gpu") == 0) {
            gpu = true;
        } else if (parsing && strcmp(arg, "--virtual-time") == 0) {
            options.virtual_time = true;
        } else if (parsing && !options.replay_input && i + 1 < argc && strcmp(arg, "--replay-input") == 0) {
            options.replay_input = argv[++i];
        } else if (parsing && (strcmp(arg, "--jit") == 0 || strcmp(arg, "--no-jit") == 0)) {
            options.jit = strcmp(arg, "--jit") == 0;
            native = NULL;
        } else if (parsing && strcmp(arg, "--aot") == 0 && i + 1 < argc) {
            native = argv[++i];
            options.jit = false;
        } else if (parsing && strcmp(arg, "--bytecode") == 0 && !entry && i + 1 < argc) {
            entry = argv[++i];
            bytecode = true;
        } else if (parsing && strcmp(arg, "--root") == 0 && !root && i + 1 < argc) {
            root = argv[++i];
        } else if (parsing && strcmp(arg, "--output") == 0 && !output && i + 1 < argc) {
            output = argv[++i];
        } else if (parsing && strcmp(arg, "--warmup") == 0 && i + 1 < argc) {
            if (!parse_count(argv[++i], UINT32_MAX, &warmup)) {
                return usage(stderr, 2);
            }
        } else if (parsing && strcmp(arg, "--samples") == 0 && i + 1 < argc) {
            if (!parse_count(argv[++i], 100000, &samples)) {
                return usage(stderr, 2);
            }
        } else if (!entry && (!parsing || arg[0] != '-')) {
            entry = arg;
        } else {
            return usage(stderr, 2);
        }
    }
    return entry && (!native || bytecode) ? run_profile(entry, root, output, bytecode, native,
                                                       warmup, samples, gpu, options) : usage(stderr, 2);
}
