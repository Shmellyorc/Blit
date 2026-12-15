#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "crash_report.h"
#include "paths.h"
#include "wire.h"

#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

static _Atomic intptr_t target = -1;
static atomic_flag context_lock = ATOMIC_FLAG_INIT;
static atomic_flag reporting = ATOMIC_FLAG_INIT;
static atomic_uchar context[8192];
static atomic_size_t context_length;
static const Source *last_source;
static Span last_span;
static Text last_function;
static Text last_operation;

static bool write_bytes(intptr_t handle, const char *text, size_t length)
{
    while (length) {
#ifdef _WIN32
        DWORD wrote;
        DWORD chunk = length > UINT32_MAX ? UINT32_MAX : (DWORD)length;
        if (!WriteFile((HANDLE)handle, text, chunk, &wrote, NULL) || !wrote) {
            return false;
        }
        size_t count = wrote;
#else
        ssize_t wrote = write((int)handle, text, length);
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        if (wrote <= 0) {
            return false;
        }
        size_t count = (size_t)wrote;
#endif
        text += count;
        length -= count;
    }
    return true;
}

static void write_failure(Text reason, unsigned code)
{
    intptr_t handle = atomic_load_explicit(&target, memory_order_acquire);
    if (handle == -1 || atomic_flag_test_and_set_explicit(&reporting, memory_order_acquire)) {
        return;
    }
    static const char start[] = "{\"version\":1,\"status\":\"crashed\",\"reason\":\"";
    static const char code_key[] = "\",\"code\":";
    static const char context_key[] = ",\"context\":";
    char number[sizeof(unsigned) * CHAR_BIT];
    size_t from = sizeof number;
    do {
        number[--from] = (char)('0' + code % 10);
        code /= 10;
    } while (code);
    write_bytes(handle, start, sizeof start - 1);
    write_bytes(handle, reason.data, reason.length);
    write_bytes(handle, code_key, sizeof code_key - 1);
    write_bytes(handle, number + from, sizeof number - from);
    write_bytes(handle, context_key, sizeof context_key - 1);
    if (atomic_flag_test_and_set_explicit(&context_lock, memory_order_acquire)) {
        write_bytes(handle, "null", 4);
    } else {
        size_t length = atomic_load_explicit(&context_length, memory_order_relaxed);
        if (!length) {
            write_bytes(handle, "null", 4);
        }
        char chunk[256];
        for (size_t i = 0; i < length;) {
            size_t count = length - i < sizeof chunk ? length - i : sizeof chunk;
            for (size_t j = 0; j < count; ++j) {
                chunk[j] = (char)atomic_load_explicit(&context[i + j], memory_order_relaxed);
            }
            if (!write_bytes(handle, chunk, count)) {
                break;
            }
            i += count;
        }
        atomic_flag_clear_explicit(&context_lock, memory_order_release);
    }
    write_bytes(handle, "}\n", 2);
}

#ifdef _WIN32
static LPTOP_LEVEL_EXCEPTION_FILTER previous_filter;

static LONG WINAPI report_exception(EXCEPTION_POINTERS *exception)
{
    unsigned code = exception && exception->ExceptionRecord ?
                    (unsigned)exception->ExceptionRecord->ExceptionCode : 0;
    static const char reason[] = "unhandled Windows exception";
    write_failure((Text){reason, sizeof reason - 1}, code);
    return previous_filter ? previous_filter(exception) : EXCEPTION_CONTINUE_SEARCH;
}

#else

static const int signals[] = {SIGABRT, SIGBUS, SIGFPE, SIGILL, SIGSEGV};
static struct sigaction previous_actions[sizeof signals / sizeof *signals];
static size_t installed;

static void report_signal(int signum)
{
    int saved_errno = errno;
    Text reason;
    switch (signum) {
    case SIGABRT: reason = (Text){"SIGABRT", 7}; break;
    case SIGBUS: reason = (Text){"SIGBUS", 6}; break;
    case SIGFPE: reason = (Text){"SIGFPE", 6}; break;
    case SIGILL: reason = (Text){"SIGILL", 6}; break;
    default: reason = (Text){"SIGSEGV", 7}; break;
    }
    write_failure(reason, (unsigned)signum);
    errno = saved_errno;
    raise(signum);
}

static void restore_actions(void)
{
    while (installed) {
        --installed;
        sigaction(signals[installed], &previous_actions[installed], NULL);
    }
}
#endif

const char *crash_report_begin(const char *path)
{
    if (!atomic_is_lock_free(&target) || !atomic_is_lock_free(&context_length) || !atomic_is_lock_free(&context[0])) {
        return "crash reports require lock-free file handle access";
    }
    if (atomic_load_explicit(&target, memory_order_relaxed) != -1) {
        return "a crash report is already active";
    }
    last_source = NULL;
    atomic_store_explicit(&context_length, 0, memory_order_relaxed);
    atomic_flag_clear_explicit(&reporting, memory_order_release);
#ifdef _WIN32
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) {
        return "invalid crash report path";
    }
    HANDLE file = CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    free(wide);
    if (file == INVALID_HANDLE_VALUE) {
        return "cannot create crash report file";
    }
    atomic_store_explicit(&target, (intptr_t)file, memory_order_release);
    previous_filter = SetUnhandledExceptionFilter(report_exception);
#else
    int file = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file < 0) {
        return strerror(errno);
    }
    atomic_store_explicit(&target, file, memory_order_release);
    struct sigaction action = {0};
    action.sa_handler = report_signal;
    action.sa_flags = (int)SA_RESETHAND;
    sigfillset(&action.sa_mask);
    for (size_t i = 0; i < sizeof signals / sizeof *signals; ++i) {
        if (sigaction(signals[i], &action, &previous_actions[i]) != 0) {
            int error = errno;
            restore_actions();
            atomic_store_explicit(&target, -1, memory_order_release);
            close(file);
            return strerror(error);
        }
        ++installed;
    }
#endif
    return NULL;
}

void crash_report_context(const Source *source, Text logical_path, Span span, Text function, Text operation)
{
    if (source == last_source && span.start == last_span.start &&
        text_equal(function, last_function) && text_equal(operation, last_operation)) {
        return;
    }
    last_source = source;
    last_span = span;
    last_function = function;
    last_operation = operation;
    SourcePosition position = source_position(source, span.start);
    WireOutput out = {0};
    wire_raw(&out, "{\"file\":");
    wire_string(&out, logical_path.length ? logical_path : text_from_cstr(source->path));
    wire_raw(&out, ",\"function\":");
    wire_string(&out, function);
    wire_raw(&out, ",\"line\":");
    wire_int(&out, (int64_t)position.line);
    wire_raw(&out, ",\"column\":");
    wire_int(&out, (int64_t)position.column);
    wire_raw(&out, ",\"nativeOperation\":");
    if (operation.length) {
        wire_string(&out, operation);
    } else {
        wire_raw(&out, "null");
    }
    wire_raw(&out, "}");
    if (!out.failed) {
        Text encoded = string_text(out.builder.string);
        if (encoded.length <= sizeof context / sizeof *context &&
            !atomic_flag_test_and_set_explicit(&context_lock, memory_order_acquire)) {
            for (size_t i = 0; i < encoded.length; ++i) {
                atomic_store_explicit(&context[i], (unsigned char)encoded.data[i], memory_order_relaxed);
            }
            atomic_store_explicit(&context_length, encoded.length, memory_order_relaxed);
            atomic_flag_clear_explicit(&context_lock, memory_order_release);
        }
    }
    string_builder_destroy(&out.builder);
}

bool crash_report_finish(int exit_status)
{
#ifdef _WIN32
    SetUnhandledExceptionFilter(previous_filter);
#else
    restore_actions();
#endif
    intptr_t handle = atomic_exchange_explicit(&target, -1, memory_order_acq_rel);
    char report[128];
    int length = snprintf(report, sizeof report, "{\"version\":1,\"status\":\"exited\",\"exitCode\":%d}\n", exit_status);
    bool ok = length > 0 && write_bytes(handle, report, (size_t)length);
#ifdef _WIN32
    return CloseHandle((HANDLE)handle) && ok;
#else
    return close((int)handle) == 0 && ok;
#endif
}
