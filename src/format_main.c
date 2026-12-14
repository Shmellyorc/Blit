#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "formatter.h"
#include "file_system.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

typedef enum {
    FORMAT_PRINT,
    FORMAT_CHECK,
    FORMAT_WRITE,
} FormatMode;

static int usage(FILE *out, int status)
{
    fputs("Usage: blitfmt [--check|--write] FILE.bl [...]\n"
          "       blitfmt -\n"
          "\n"
          "With one file, print the formatted source. Use - to read standard input.\n"
          "Use --check to report files that need formatting or --write to update them.\n", out);
    return status;
}

static int replace_source(const char *path, Text text)
{
    StagedFile staged = {0};
    int failure = file_stage(path, &staged);
#ifndef _WIN32
    if (!failure) {
        struct stat info;
        if (stat(path, &info) || fchmod(fileno(staged.file.stream), info.st_mode & 0777)) {
            failure = errno ? errno : EIO;
        }
    }
#endif
    if (!failure) {
        failure = file_write(&staged.file, (const uint8_t *)text.data, text.length);
    }
    if (!failure) {
        failure = file_commit(&staged, path);
    }
    file_discard(&staged);
    return failure;
}

static bool format_file(const char *path, FormatMode mode)
{
    bool standard = strcmp(path, "-") == 0;
    char *canonical = standard ? NULL : path_real(path, false);
    FileStream input = {.stream = stdin, .mode = FILE_MODE_READ};
    FileBytes content = {0};
    int failure = 0;
    if (!standard) {
        FileInfo info;
        failure = canonical ? file_info(canonical, &info) : errno ? errno : EINVAL;
        if (!failure) {
            failure = info.kind == FILE_REGULAR ? file_open(canonical, FILE_MODE_READ, &input) : EINVAL;
        }
    }
    if (!failure) {
        failure = file_read(&input, FILE_READ_LIMIT, true, &content);
        if (!standard) {
            int close_failure = file_close(&input);
            if (!failure) {
                failure = close_failure;
            }
        }
    }
    const char *name = standard ? "<stdin>" : path;
    const char *bytes = content.data ? (const char *)content.data : "";
    Source source = {.path = name, .data = bytes, .length = content.count};
    Diagnostic diag = {0};
    Value output = {.kind = VALUE_VOID};
    bool ok = false;
    if (failure) {
        diagnostic_set(&diag, NULL, (Span){0}, "BL3001", "cannot read '%s': %s", name, strerror(failure));
    } else if (format_source(&source, (FormatOptions){.indent_width = 4}, &diag, &output)) {
        Text formatted = value_string_text(output);
        bool changed = !text_equal(formatted, (Text){source.data, source.length});
        ok = true;
        if (mode == FORMAT_PRINT) {
            ok = fwrite(formatted.data, 1, formatted.length, stdout) == formatted.length && fflush(stdout) == 0;
            if (!ok) {
                diagnostic_set(&diag, NULL, (Span){0}, "BL6001", "cannot write formatted source");
            }
        } else if (changed && mode == FORMAT_WRITE) {
            failure = replace_source(canonical, formatted);
            if (failure) {
                ok = false;
                diagnostic_set(&diag, NULL, (Span){0}, "BL6001", "cannot update '%s': %s", name, strerror(failure));
            }
        } else if (changed) {
            ok = false;
            diagnostic_set(&diag, NULL, (Span){0}, "BL6001", "'%s' needs formatting", name);
        }
    }
    diagnostic_write(stderr, (DiagnosticStyle){.color = diagnostic_terminal_color(stderr)}, &diag, NULL, 0);
    value_release(output);
    free(content.data);
    free(canonical);
    return ok;
}

int blit_cli(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        return usage(stdout, EXIT_SUCCESS);
    }
    int first = 1;
    FormatMode mode = FORMAT_PRINT;
    if (argc > 1 && strcmp(argv[1], "--check") == 0) {
        mode = FORMAT_CHECK;
        ++first;
    } else if (argc > 1 && strcmp(argv[1], "--write") == 0) {
        mode = FORMAT_WRITE;
        ++first;
    }
    if (first < argc && strcmp(argv[first], "--") == 0) {
        ++first;
    }
    if (first == argc || (mode == FORMAT_PRINT && first + 1 != argc)) {
        return usage(stderr, 2);
    }
    for (int i = first; i < argc; ++i) {
        if ((mode != FORMAT_PRINT && strcmp(argv[i], "-") == 0) || strcmp(argv[i], "--") == 0) {
            return usage(stderr, 2);
        }
    }
#ifdef _WIN32
    if (mode == FORMAT_PRINT && (_setmode(_fileno(stdin), _O_BINARY) < 0 ||
                                _setmode(_fileno(stdout), _O_BINARY) < 0)) {
        fputs("cannot set binary mode for formatted source\n", stderr);
        return EXIT_FAILURE;
    }
#endif
    int status = EXIT_SUCCESS;
    for (int i = first; i < argc; ++i) {
        if (!format_file(argv[i], mode)) {
            status = EXIT_FAILURE;
        }
    }
    return status;
}
