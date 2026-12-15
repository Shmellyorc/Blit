#include "test_runner.h"
#include "file_system.h"
#include "json.h"
#include "paths.h"
#include "runtime_clock.h"
#include "string_value.h"
#include "vm.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum { CAPTURE_LIMIT = 4 * 1024 * 1024 };

typedef struct {
    size_t passed;
    size_t failed;
    size_t skipped;
    bool json;
    bool report_failed;
} TestReport;

typedef struct {
    FILE *out;
    FILE *err;
} Capture;

static int compare_path(const void *left, const void *right)
{
    return strcmp(*(char *const *)left, *(char *const *)right);
}

static bool contains_path(const FileNames *paths, const char *path)
{
    for (size_t i = 0; i < paths->count; ++i) {
        if (strcmp(paths->data[i], path) == 0) {
            return true;
        }
    }
    return false;
}

static bool test_filename(const char *name)
{
    const char suffix[] = ".test.bl";
    size_t length = strlen(name);
    return length > sizeof suffix - 1 && strcmp(name + length - sizeof suffix + 1, suffix) == 0;
}

static int discover_files(char *root, FileNames *files)
{
    FileNames directories = {0};
    char *first = path_combine(root, (Text){0});
    if (!first || !VECTOR_PUSH(&directories, first)) {
        free(first);
        return ENOMEM;
    }
    int error = 0;
    for (size_t i = 0; !error && i < directories.count; ++i) {
        FileNames names = {0};
        const char *directory = directories.data[i];
        error = file_list(directory, &names);
        for (size_t j = 0; !error && j < names.count; ++j) {
            const char *name = names.data[j];
            char *child = path_combine(directory, text_from_cstr(name));
            if (!child) {
                error = ENOMEM;
                break;
            }
            FileInfo info;
            int status = file_info(child, &info);
            if (status && status != ENOENT) {
                error = status;
            } else if (!status && (info.kind == FILE_DIRECTORY || (info.kind == FILE_REGULAR && test_filename(name)))) {
                bool folder = info.kind == FILE_DIRECTORY;
                char *real = path_real(child, folder);
                FileNames *list = folder ? &directories : files;
                if (!real) {
                    error = errno;
                } else if (!path_contains(root, real) || contains_path(list, real)) {
                    free(real);
                } else if (!VECTOR_PUSH(list, real)) {
                    free(real);
                    error = ENOMEM;
                }
            }
            free(child);
        }
        file_names_destroy(&names);
    }
    file_names_destroy(&directories);
    if (!error && files->count > 1) {
        qsort(files->data, files->count, sizeof *files->data, compare_path);
    }
    return error;
}

static bool open_capture(Capture *capture)
{
    *capture = (Capture){.out = tmpfile(), .err = tmpfile()};
    return capture->out && capture->err;
}

static void close_capture(Capture *capture)
{
    if (capture->out) {
        fclose(capture->out);
    }
    if (capture->err) {
        fclose(capture->err);
    }
    *capture = (Capture){0};
}

static bool read_capture(FILE *stream, StringBuilder *builder)
{
    if (fflush(stream) != 0 || fseek(stream, 0, SEEK_SET) != 0) {
        return false;
    }
    char chunk[8192];
    size_t left = CAPTURE_LIMIT;
    while (left) {
        size_t requested = left < sizeof chunk ? left : sizeof chunk;
        size_t count = fread(chunk, 1, requested, stream);
        if (!string_builder_append(builder, (Text){chunk, count})) {
            return false;
        }
        if (count < requested) {
            return !ferror(stream);
        }
        left -= count;
    }
    if (fgetc(stream) != EOF) {
        return string_builder_append(builder, text_from_cstr("\n[report output truncated]\n"));
    }
    return !ferror(stream);
}

static bool json_text(Text text)
{
    StringBuilder repaired = {0};
    size_t start = 0;
    for (size_t i = 0; i < text.length;) {
        size_t width = utf8_width(text.data + i, text.length - i);
        if (width) {
            i += width;
        } else {
            if (!string_builder_append(&repaired, (Text){text.data + start, i - start}) ||
                !string_builder_append(&repaired, text_from_cstr("\xef\xbf\xbd"))) {
                string_builder_destroy(&repaired);
                fputs("null", stdout);
                return false;
            }
            start = ++i;
        }
    }
    Value fixed = value_string(text);
    if (start) {
        if (!string_builder_append(&repaired, (Text){text.data + start, text.length - start})) {
            string_builder_destroy(&repaired);
            fputs("null", stdout);
            return false;
        }
        fixed = string_builder_finish(&repaired);
    }
    Value encoded;
    const char *failure = json_encode(NULL, fixed, &encoded);
    value_release(fixed);
    if (failure) {
        fputs("null", stdout);
        return false;
    }
    bool ok = value_print(stdout, encoded);
    value_release(encoded);
    return ok;
}

static void report_case(TestReport *report, const char *source, Text name, const char *status, size_t leaks,
                        bool measured, uint64_t duration, Capture *capture)
{
    bool passed = strcmp(status, "passed") == 0;
    StringBuilder out = {0}, err = {0};
    bool captured = read_capture(capture->out, &out) && read_capture(capture->err, &err);
    Value output = string_builder_finish(&out), errors = string_builder_finish(&err);
    Text stdout_text = value_string_text(output), stderr_text = value_string_text(errors);
    if (report->json) {
        if (report->passed || report->failed) {
            fputs(",", stdout);
        }
        fputs("{\"file\":", stdout);
        bool file_ok = json_text(text_from_cstr(source));
        fputs(",\"name\":", stdout);
        bool name_ok = json_text(name);
        fprintf(stdout, ",\"status\":\"%s\",\"duration_ns\":", status);
        if (measured) {
            fprintf(stdout, "%" PRIu64, duration);
        } else {
            fputs("null", stdout);
        }
        fprintf(stdout, ",\"leaks\":%zu,\"stdout\":", leaks);
        bool output_ok = json_text(stdout_text);
        fputs(",\"stderr\":", stdout);
        bool error_ok = json_text(stderr_text);
        fputc('}', stdout);
        report->report_failed |= !(file_ok && name_ok && output_ok && error_ok);
    } else {
        fprintf(stdout, "%s %s", passed ? "PASS" : "FAIL", source);
        if (name.length) {
            fprintf(stdout, "::%.*s", (int)name.length, name.data);
        }
        if (measured) {
            fprintf(stdout, " (%.3f ms)", (double)duration / 1.0e6);
        }
        fputc('\n', stdout);
        if (!passed && stdout_text.length) {
            fwrite(stdout_text.data, 1, stdout_text.length, stdout);
        }
        if (stderr_text.length) {
            fwrite(stderr_text.data, 1, stderr_text.length, stderr);
        }
    }
    value_release(output);
    value_release(errors);
    report->report_failed |= !captured;
    report->passed += passed;
    report->failed += !passed;
}

static void report_warnings(const Program *program, FILE *errors)
{
    for (size_t i = 0; i < program->warnings.count; ++i) {
        diagnostic_print(errors, &program->warnings.data[i]);
    }
}

static void run_file(const char *entry, const char *root, const char *filter, const char *replay, TestReport *report)
{
    Program program = {0};
    BlitTests tests = {0};
    Capture capture;
    if (!open_capture(&capture)) {
        close_capture(&capture);
        report->report_failed = true;
        return;
    }
    Diagnostic diag = {0};
    bool loaded = program_load(&program, entry, root, &diag) && program_compile_modules(&program, &diag);
    if (!loaded) {
        report_warnings(&program, capture.err);
        diagnostic_print(capture.err, &diag);
    }
    VmTest registration = {.discovered = &tests};
    VmOptions options = {.virtual_time = true, .replay_input = replay, .test = &registration};
    if (loaded) {
        loaded = vm_run_source(&program, capture.out, capture.err, &options) == EXIT_SUCCESS;
    }
    if (!loaded) {
        report_case(report, entry, text_from_cstr(""), "error", 0, false, 0, &capture);
    }
    close_capture(&capture);
    for (size_t i = 0; i < tests.count; ++i) {
        const BlitTest *test = &tests.data[i];
        if (loaded && (!filter || strstr(test->name.data, filter))) {
            if (!open_capture(&capture)) {
                close_capture(&capture);
                report->report_failed = true;
            } else {
                VmTest selected = {.selected = i, .expected = test};
                options.test = &selected;
                options.debug_memory = true;
                report_warnings(&program, capture.err);
                uint64_t start = 0, end = 0;
                bool timed = runtime_clock_now(&start);
                int status = vm_run_source(&program, capture.out, capture.err, &options);
                timed = timed && runtime_clock_now(&end) && end >= start;
                report_case(report, test->source->path, test->name, status == 0 ? "passed" : "failed",
                            selected.leaks, timed, timed ? end - start : 0, &capture);
                close_capture(&capture);
            }
        } else if (loaded) {
            ++report->skipped;
        }
        free((char *)test->name.data);
    }
    free(tests.data);
    program_destroy(&program);
}

static int test_usage(FILE *out, int status)
{
    fputs("Usage: blit test [--filter TEXT] [--json] [--root PROJECT] [--replay-input FILE] [FILE.bl|DIRECTORY]\n", out);
    return status;
}

static char *test_root(const char *configured, const char *entry, bool directory)
{
    if (configured) {
        return path_real(configured, true);
    }
    char *cwd = path_real(".", true);
    if (cwd && path_contains(cwd, entry)) {
        return cwd;
    }
    free(cwd);
    return directory ? path_combine(entry, (Text){0}) : path_directory(entry);
}

static void path_error(TestReport *report, const char *path, const char *message, int error)
{
    Capture capture;
    if (open_capture(&capture)) {
        fprintf(capture.err, "%s '%s': %s\n", message, path, strerror(error));
        report_case(report, path, text_from_cstr(""), "error", 0, false, 0, &capture);
    } else {
        report->report_failed = true;
        fprintf(stderr, "%s '%s': %s\n", message, path, strerror(error));
    }
    close_capture(&capture);
}

static int finish_report(TestReport *report)
{
    if (report->json) {
        fprintf(stdout, "],\"passed\":%zu,\"failed\":%zu,\"skipped\":%zu,\"report_error\":%s}\n",
                report->passed, report->failed, report->skipped, report->report_failed ? "true" : "false");
    } else {
        printf("%zu passed, %zu failed, %zu skipped\n", report->passed, report->failed, report->skipped);
    }
    if (report->report_failed) {
        fputs("test output could not be captured or written completely\n", stderr);
    }
    if (!report->passed && !report->failed && !report->report_failed) {
        fputs("no matching tests\n", stderr);
    }
    bool output_ok = fflush(stdout) == 0;
    return report->failed || report->report_failed || !report->passed || !output_ok ? EXIT_FAILURE : EXIT_SUCCESS;
}

int run_tests(int argc, char **argv)
{
    const char *target = NULL, *filter = NULL, *project = NULL, *replay = NULL;
    bool options = true;
    TestReport report = {0};
    for (int i = 0; i < argc; ++i) {
        const char *argument = argv[i];
        if (options && strcmp(argument, "--") == 0) {
            options = false;
        } else if (options && strcmp(argument, "--json") == 0) {
            report.json = true;
        } else if (options && strcmp(argument, "--help") == 0) {
            return test_usage(stdout, EXIT_SUCCESS);
        } else if (options && i + 1 < argc && strcmp(argument, "--filter") == 0) {
            filter = argv[++i];
        } else if (options && i + 1 < argc && strcmp(argument, "--root") == 0) {
            project = argv[++i];
        } else if (options && !replay && i + 1 < argc && strcmp(argument, "--replay-input") == 0) {
            replay = argv[++i];
        } else if ((options && argument[0] == '-') || target) {
            return test_usage(stderr, 2);
        } else {
            target = argument;
        }
    }
    if (!target) {
        target = "tests";
    }
    if (report.json) {
        fputs("{\"tests\":[", stdout);
    }
    char *directory = path_real(target, true);
    char *entry = directory ? directory : path_real(target, false);
    if (!entry) {
        path_error(&report, target, "cannot find test path", errno);
        return finish_report(&report);
    }
    char *root = test_root(project, entry, directory != NULL);
    if (!root) {
        path_error(&report, project ? project : target, "cannot resolve test project root", errno ? errno : ENOMEM);
        free(entry);
        return finish_report(&report);
    }
    FileNames files = {0};
    int error = directory ? discover_files(directory, &files) : 0;
    if (error) {
        path_error(&report, target, "cannot discover tests under", error);
    } else if (directory) {
        for (size_t i = 0; i < files.count; ++i) {
            run_file(files.data[i], root, filter, replay, &report);
        }
    } else {
        run_file(entry, root, filter, replay, &report);
    }
    file_names_destroy(&files);
    free(root);
    free(entry);
    return finish_report(&report);
}
