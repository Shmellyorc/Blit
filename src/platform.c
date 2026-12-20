#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "platform.h"
#include "paths.h"
#include "runtime_clock.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <wchar.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

#ifdef __linux__
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_video.h>
#include <sys/sysinfo.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <sys/sysctl.h>
#endif

enum { CLIPBOARD_LIMIT = 16 * 1024 * 1024 };
#define CLIPBOARD_TIMEOUT UINT64_C(3000000000)

char *platform_executable(void)
{
#ifdef _WIN32
    wchar_t path[32768];
    DWORD size = GetModuleFileNameW(NULL, path, (DWORD)(sizeof path / sizeof path[0]));
    return size && size < sizeof path / sizeof path[0] ? path_wide_to_utf8(path) : NULL;
#elif defined(__APPLE__)
    char local[1024];
    uint32_t size = sizeof local;
    if (_NSGetExecutablePath(local, &size) == 0) {
        return strdup(local);
    }
    char *path = malloc(size);
    if (!path || _NSGetExecutablePath(path, &size) != 0) {
        free(path);
        return NULL;
    }
    return path;
#elif defined(__linux__)
    return strdup("/proc/self/exe");
#else
    return NULL;
#endif
}

HostPlatform platform_id(void)
{
#if defined(__EMSCRIPTEN__)
    return HOST_WEB;
#elif defined(_WIN32)
    return HOST_WINDOWS;
#elif defined(__APPLE__)
    return HOST_MACOS;
#elif defined(__linux__)
    return HOST_LINUX;
#else
    return HOST_UNKNOWN;
#endif
}

Text platform_tag(HostPlatform platform)
{
    switch (platform) {
    case HOST_LINUX: return (Text){"linux", sizeof "linux" - 1};
    case HOST_WINDOWS: return (Text){"windows", sizeof "windows" - 1};
    case HOST_MACOS: return (Text){"macos", sizeof "macos" - 1};
    case HOST_WEB: return (Text){"web", sizeof "web" - 1};
    default: return (Text){"unknown", sizeof "unknown" - 1};
    }
}

HostArchitecture platform_architecture(void)
{
#if defined(__wasm32__)
    return ARCH_WASM32;
#elif defined(__wasm64__)
    return ARCH_WASM64;
#elif defined(__x86_64__) || defined(_M_X64)
    return ARCH_X64;
#elif defined(__aarch64__) || defined(_M_ARM64)
    return ARCH_ARM64;
#elif defined(__i386__) || defined(_M_IX86)
    return ARCH_X86;
#elif defined(__arm__) || defined(_M_ARM)
    return ARCH_ARM32;
#elif defined(__riscv) && __riscv_xlen == 64
    return ARCH_RISCV64;
#else
    return ARCH_UNKNOWN;
#endif
}

int64_t platform_cpu_count(void)
{
#ifdef _WIN32
    return (int64_t)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
#else
    long processors = sysconf(_SC_NPROCESSORS_ONLN);
    return processors > 0 ? processors : 0;
#endif
}

bool platform_memory(HostMemory *result)
{
    uint64_t total, available;
#ifdef _WIN32
    MEMORYSTATUSEX info = {.dwLength = sizeof info};
    if (!GlobalMemoryStatusEx(&info)) {
        return false;
    }
    total = info.ullTotalPhys;
    available = info.ullAvailPhys;
#elif defined(__APPLE__)
    uint64_t physical;
    size_t size = sizeof physical;
    vm_statistics64_data_t info;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t page_size;
    mach_port_t host = mach_host_self();
    bool have_stats = host_page_size(host, &page_size) == KERN_SUCCESS &&
        host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&info, &count) == KERN_SUCCESS;
    mach_port_deallocate(mach_task_self(), host);
    if (!have_stats || sysctlbyname("hw.memsize", &physical, &size, NULL, 0) != 0) {
        return false;
    }
    total = physical;
    available = ((uint64_t)info.free_count + info.inactive_count) * page_size;
#elif defined(__linux__)
    struct sysinfo info;
    if (sysinfo(&info) != 0 || !info.mem_unit || info.totalram > UINT64_MAX / info.mem_unit) {
        return false;
    }
    total = (uint64_t)info.totalram * info.mem_unit;
    available = (uint64_t)info.freeram * info.mem_unit;
    FILE *memory = fopen("/proc/meminfo", "r");
    if (memory) {
        char line[192];
        while (fgets(line, sizeof line, memory)) {
            unsigned long long blocks;
            if (sscanf(line, "MemAvailable: %llu kB", &blocks) == 1 && blocks <= UINT64_MAX / 1024) {
                available = (uint64_t)blocks * 1024;
                break;
            }
        }
        fclose(memory);
    }
#else
    return false;
#endif
    if (total > INT64_MAX || !total) {
        return false;
    }
    *result = (HostMemory){(int64_t)total, (int64_t)(available > total ? total : available)};
    return true;
}

char *platform_language(void)
{
#ifdef _WIN32
    wchar_t name[LOCALE_NAME_MAX_LENGTH];
    return GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) ? path_wide_to_utf8(name) : NULL;
#elif defined(__APPLE__)
    CFArrayRef favorites = CFLocaleCopyPreferredLanguages();
    char text[128];
    bool found = favorites && CFArrayGetCount(favorites) &&
        CFStringGetCString((CFStringRef)CFArrayGetValueAtIndex(favorites, 0), text, sizeof text, kCFStringEncodingUTF8);
    if (favorites) {
        CFRelease(favorites);
    }
    return path_combine("", text_from_cstr(found ? text : "und"));
#else
    const char *value = getenv("LC_ALL");
    if (!value || !*value) {
        value = getenv("LC_MESSAGES");
    }
    if (!value || !*value) {
        value = getenv("LANG");
    }
    Text locale = value ? (Text){value, strcspn(value, ".@")} : (Text){0};
    if (!locale.length || text_equal(locale, text_from_cstr("C")) || text_equal(locale, text_from_cstr("POSIX"))) {
        locale = text_from_cstr("und");
    }
    char *language = path_combine("", locale);
    if (language) {
        for (size_t i = 0; i < locale.length; ++i) {
            char c = language[i];
            if (c == '_') {
                language[i] = '-';
            } else if (!(c == '-' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                free(language);
                return path_combine("", text_from_cstr("und"));
            }
        }
    }
    return language;
#endif
}

#ifdef __linux__
static bool battery_field(const char *directory, const char *name, char output[64])
{
    char *path = path_combine(directory, text_from_cstr(name));
    if (!path) {
        return false;
    }
    FILE *file = fopen(path, "r");
    free(path);
    if (!file) {
        return false;
    }
    bool ok = fgets(output, 64, file) != NULL;
    fclose(file);
    if (ok) {
        output[strcspn(output, "\r\n")] = '\0';
    }
    return ok;
}
#endif

bool platform_battery(HostBattery *result)
{
#ifdef _WIN32
    SYSTEM_POWER_STATUS info;
    if (!GetSystemPowerStatus(&info) || info.BatteryFlag == 255 || (info.BatteryFlag & 128) || info.BatteryLifePercent > 100) {
        return false;
    }
    *result = (HostBattery){info.BatteryLifePercent, (info.BatteryFlag & 8) != 0};
    return true;
#elif defined(__APPLE__)
    CFTypeRef snapshot = IOPSCopyPowerSourcesInfo();
    if (!snapshot) {
        return false;
    }
    CFArrayRef sources = IOPSCopyPowerSourcesList(snapshot);
    bool found = false;
    for (CFIndex i = 0; sources && i < CFArrayGetCount(sources); ++i) {
        CFDictionaryRef info = IOPSGetPowerSourceDescription(snapshot, CFArrayGetValueAtIndex(sources, i));
        CFTypeRef type = info ? CFDictionaryGetValue(info, CFSTR(kIOPSTypeKey)) : NULL;
        if (!type || !CFEqual(type, CFSTR(kIOPSInternalBatteryType))) {
            continue;
        }
        CFNumberRef level = (CFNumberRef)CFDictionaryGetValue(info, CFSTR(kIOPSCurrentCapacityKey));
        CFNumberRef full = (CFNumberRef)CFDictionaryGetValue(info, CFSTR(kIOPSMaxCapacityKey));
        CFBooleanRef charging = (CFBooleanRef)CFDictionaryGetValue(info, CFSTR(kIOPSIsChargingKey));
        int capacity, maximum;
        if (level && full && CFNumberGetValue(level, kCFNumberIntType, &capacity) &&
            CFNumberGetValue(full, kCFNumberIntType, &maximum) && maximum > 0 && capacity >= 0 && capacity <= maximum) {
            *result = (HostBattery){(unsigned)((int64_t)capacity * 100 / maximum),
                                    charging && CFBooleanGetValue(charging)};
            found = true;
            break;
        }
    }
    if (sources) {
        CFRelease(sources);
    }
    CFRelease(snapshot);
    return found;
#elif defined(__linux__)
    const char *root = "/sys/class/power_supply";
    FileNames names = {0};
    bool found = false;
    if (file_list(root, &names) == 0) {
        for (size_t i = 0; i < names.count; ++i) {
            char *source = path_combine(root, text_from_cstr(names.data[i]));
            char kind[64], capacity[64], status[64];
            if (source && battery_field(source, "type", kind) && strcmp(kind, "Battery") == 0 &&
                battery_field(source, "capacity", capacity) && battery_field(source, "status", status)) {
                char *end;
                long percentage = strtol(capacity, &end, 10);
                if (end != capacity && !*end && percentage >= 0 && percentage <= 100) {
                    *result = (HostBattery){(unsigned)percentage, strcmp(status, "Charging") == 0};
                    found = true;
                }
            }
            free(source);
            if (found) {
                break;
            }
        }
    }
    file_names_destroy(&names);
    return found;
#else
    (void)result;
    return false;
#endif
}

static bool letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool platform_url(Text target)
{
    if (!target.length || !letter(target.data[0])) {
        return false;
    }
    size_t i = 1;
    for (; i < target.length && target.data[i] != ':'; ++i) {
        char c = target.data[i];
        if (!(letter(c) || (c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.')) {
            return false;
        }
    }
    if (i == target.length || i + 1 == target.length) {
        return false;
    }
    for (++i; i < target.length; ++i) {
        unsigned char c = (unsigned char)target.data[i];
        if (c <= 0x20 || c == 0x7f) {
            return false;
        }
    }
    return true;
}

#ifdef _WIN32
void platform_reap(HostProcesses *state)
{
    (void)state;
}

int platform_open(HostProcesses *state, const char *target, bool directory)
{
    (void)state;
    wchar_t *wide = directory ? path_utf8_to_wide(target) : text_utf8_to_wide(target);
    if (!wide) {
        return errno;
    }
    INT_PTR status = (INT_PTR)ShellExecuteW(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
    free(wide);
    if (status > 32) {
        return 0;
    }
    if (status == SE_ERR_ACCESSDENIED) {
        return EACCES;
    }
    return status == SE_ERR_FNF || status == SE_ERR_PNF ? ENOENT : EIO;
}

int platform_clipboard_read(FileBytes *result, bool *has_text)
{
    if (!OpenClipboard(NULL)) {
        return EACCES;
    }
    *has_text = IsClipboardFormatAvailable(CF_UNICODETEXT) != 0;
    int error = 0;
    if (*has_text) {
        HANDLE data = GetClipboardData(CF_UNICODETEXT);
        SIZE_T size = data ? GlobalSize(data) : 0;
        const wchar_t *wide = size ? GlobalLock(data) : NULL;
        char *text = NULL;
        if (!wide) {
            error = EIO;
        } else if (size > (SIZE_T)CLIPBOARD_LIMIT * sizeof *wide) {
            error = EFBIG;
        } else if (!wmemchr(wide, 0, size / sizeof *wide)) {
            error = EILSEQ;
        } else {
            text = path_wide_to_utf8(wide);
            if (!text) {
                error = errno;
            }
        }
        if (wide) {
            GlobalUnlock(data);
        }
        if (text) {
            size_t length = strlen(text);
            if (length > CLIPBOARD_LIMIT) {
                free(text);
                error = EFBIG;
            } else {
                *result = (FileBytes){(uint8_t *)text, length, length + 1};
            }
        }
    }
    CloseClipboard();
    return error;
}

int platform_clipboard_write(Text text)
{
    if (text.length > CLIPBOARD_LIMIT || (text.length && memchr(text.data, 0, text.length))) {
        return text.length > CLIPBOARD_LIMIT ? EFBIG : EINVAL;
    }
    char *terminated = path_combine("", text);
    if (!terminated) {
        return ENOMEM;
    }
    wchar_t *wide = text_utf8_to_wide(terminated);
    free(terminated);
    if (!wide) {
        return errno;
    }
    SIZE_T size = (wcslen(wide) + 1) * sizeof *wide;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    void *copy = memory ? GlobalLock(memory) : NULL;
    if (!copy) {
        free(wide);
        if (memory) {
            GlobalFree(memory);
        }
        return ENOMEM;
    }
    memcpy(copy, wide, size);
    GlobalUnlock(memory);
    free(wide);
    HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL,
                                 GetModuleHandleW(NULL), NULL);
    int error = EACCES;
    if (owner && OpenClipboard(owner)) {
        if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory)) {
            memory = NULL;
            error = 0;
        }
        CloseClipboard();
    }
    if (owner) {
        DestroyWindow(owner);
    }
    if (memory) {
        GlobalFree(memory);
    }
    return error;
}
#else
#ifndef __APPLE__
static bool environment_set(const char *key)
{
    const char *value = getenv(key);
    return value && *value;
}
#endif

static int host_redirect(posix_spawn_file_actions_t *actions, int source, int destination, int mode)
{
    return source >= 0 ? posix_spawn_file_actions_adddup2(actions, source, destination) :
                         posix_spawn_file_actions_addopen(actions, destination, "/dev/null", mode, 0);
}

static int spawn_host(char *const command[], int input, int output, pid_t *pid)
{
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error) {
        return error;
    }
    error = host_redirect(&actions, input, STDIN_FILENO, O_RDONLY);
    if (!error) {
        error = host_redirect(&actions, output, STDOUT_FILENO, O_WRONLY);
    }
    if (!error) {
        error = host_redirect(&actions, -1, STDERR_FILENO, O_WRONLY);
    }
    if (!error) {
        error = posix_spawnp(pid, command[0], &actions, NULL, command, environ);
    }
    posix_spawn_file_actions_destroy(&actions);
    return error;
}

void platform_reap(HostProcesses *state)
{
    size_t active = 0;
    for (size_t i = 0; i < state->count; ++i) {
        pid_t pid = (pid_t)state->processes[i];
        pid_t status = waitpid(pid, NULL, WNOHANG);
        if (!status || (status < 0 && errno == EINTR)) {
            state->processes[active++] = pid;
        }
    }
    state->count = active;
}

int platform_open(HostProcesses *state, const char *target, bool directory)
{
    (void)directory;
#ifdef __APPLE__
    char *argv[] = {"open", "--", (char *)target, NULL};
#else
    if (!environment_set("DISPLAY") && !environment_set("WAYLAND_DISPLAY")) {
        return ENOTSUP;
    }
    char *argv[] = {"xdg-open", (char *)target, NULL};
#endif
    platform_reap(state);
    if (!reserve(&state->processes, &state->capacity, state->count + 1, sizeof *state->processes)) {
        return ENOMEM;
    }
    pid_t pid;
    int error = spawn_host(argv, -1, -1, &pid);
    if (!error) {
        state->processes[state->count++] = pid;
    }
    return error;
}

static char *const *clipboard_command(bool writing)
{
#ifdef __APPLE__
    static char *const copy[] = {"pbcopy", NULL};
    static char *const paste[] = {"pbpaste", "-Prefer", "txt", NULL};
    return writing ? copy : paste;
#else
    static char *const wl_copy[] = {"wl-copy", "--type", "text/plain;charset=utf-8", NULL};
    static char *const wl_paste[] = {"wl-paste", "--no-newline", "--type", "text", NULL};
    static char *const x_copy[] = {"xclip", "-selection", "clipboard", "-in", "-silent", NULL};
    static char *const x_paste[] = {"xclip", "-selection", "clipboard", "-out", NULL};
    if (environment_set("WAYLAND_DISPLAY")) {
        return writing ? wl_copy : wl_paste;
    }
    return environment_set("DISPLAY") ? (writing ? x_copy : x_paste) : NULL;
#endif
}

static bool clipboard_deadline(uint64_t *deadline)
{
    uint64_t now;
    if (!runtime_clock_now(&now) || now > UINT64_MAX - CLIPBOARD_TIMEOUT) {
        return false;
    }
    *deadline = now + CLIPBOARD_TIMEOUT;
    return true;
}

static void cancel_helper(pid_t pid)
{
    kill(pid, SIGKILL);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
    }
}

static int wait_helper(pid_t pid, uint64_t deadline)
{
    for (;;) {
        int status;
        pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) {
            return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : EIO;
        }
        if (result < 0 && errno != EINTR) {
            return errno;
        }
        uint64_t now;
        if (!runtime_clock_now(&now) || now >= deadline) {
            cancel_helper(pid);
            return ETIMEDOUT;
        }
        uint64_t wait = deadline - now < 5000000 ? deadline : now + 5000000;
        if (!runtime_clock_sleep_until(wait)) {
            cancel_helper(pid);
            return EIO;
        }
    }
}

static int capture_helper(int fd, uint64_t deadline, FileBytes *result)
{
    FileBytes output = {0};
    int error = 0;
    for (;;) {
        uint64_t now;
        if (!runtime_clock_now(&now) || now >= deadline) {
            error = ETIMEDOUT;
            break;
        }
        struct pollfd pipe = {.fd = fd, .events = POLLIN};
        int ready = poll(&pipe, 1, (int)((deadline - now + 999999) / 1000000));
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0) {
            error = ready == 0 ? ETIMEDOUT : errno;
            break;
        }
        uint8_t chunk[4096];
        ssize_t got = read(fd, chunk, sizeof chunk);
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got <= 0) {
            error = got == 0 ? 0 : errno;
            break;
        }
        size_t length = (size_t)got;
        if (length > CLIPBOARD_LIMIT - output.count ||
            !reserve(&output.data, &output.capacity, output.count + length, 1)) {
            error = length > CLIPBOARD_LIMIT - output.count ? EFBIG : ENOMEM;
            break;
        }
        memcpy(output.data + output.count, chunk, length);
        output.count += length;
    }
    if (error) {
        free(output.data);
    } else {
        *result = output;
    }
    return error;
}

#ifdef __linux__
static bool sdl_desktop_clipboard(void)
{
    const char *driver = SDL_GetCurrentVideoDriver();
    return driver && (strcmp(driver, "wayland") == 0 || strcmp(driver, "x11") == 0);
}
#endif

int platform_clipboard_read(FileBytes *result, bool *has_text)
{
#ifdef __linux__
    if (sdl_desktop_clipboard()) {
        char *text = SDL_GetClipboardText();
        if (text) {
            size_t length = strlen(text);
            *has_text = length != 0;
            int error = 0;
            if (length > CLIPBOARD_LIMIT) {
                error = EFBIG;
            } else if (length) {
                uint8_t *data = malloc(length + 1);
                if (!data) {
                    error = ENOMEM;
                } else {
                    memcpy(data, text, length + 1);
                    *result = (FileBytes){data, length, length + 1};
                }
            }
            SDL_free(text);
            return error;
        }
    }
#endif
    char *const *command = clipboard_command(false);
    uint64_t deadline;
    if (!command || !clipboard_deadline(&deadline)) {
        return ENOTSUP;
    }
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        return errno;
    }
    pid_t pid;
    int error = 0;
    if (fcntl(pipefd[0], F_SETFD, FD_CLOEXEC) || fcntl(pipefd[1], F_SETFD, FD_CLOEXEC)) {
        error = errno;
    } else {
        error = spawn_host(command, -1, pipefd[1], &pid);
    }
    close(pipefd[1]);
    if (error) {
        close(pipefd[0]);
        return error;
    }
    error = capture_helper(pipefd[0], deadline, result);
    close(pipefd[0]);
    if (error) {
        cancel_helper(pid);
    } else {
        error = wait_helper(pid, deadline);
        if (error) {
            free(result->data);
            *result = (FileBytes){0};
        }
    }
    *has_text = !error;
    return error;
}

int platform_clipboard_write(Text text)
{
    if (text.length > CLIPBOARD_LIMIT || (text.length && memchr(text.data, 0, text.length))) {
        return text.length > CLIPBOARD_LIMIT ? EFBIG : EINVAL;
    }
#ifdef __linux__
    if (sdl_desktop_clipboard()) {
        char *terminated = path_combine("", text);
        if (!terminated) return ENOMEM;
        bool copied = SDL_SetClipboardText(terminated);
        free(terminated);
        if (copied) return 0;
    }
#endif
    char *const *command = clipboard_command(true);
    uint64_t deadline;
    if (!command || !clipboard_deadline(&deadline)) {
        return ENOTSUP;
    }
    FILE *file = tmpfile();
    if (!file) {
        return errno;
    }
    int fd = fileno(file);
    int error = 0;
    pid_t pid;
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) || (text.length && fwrite(text.data, 1, text.length, file) != text.length) ||
        fflush(file) || fseek(file, 0, SEEK_SET)) {
        error = errno ? errno : EIO;
    } else {
        error = spawn_host(command, fd, -1, &pid);
    }
    fclose(file);
    return error ? error : wait_helper(pid, deadline);
}
#endif

void platform_close_processes(HostProcesses *state)
{
    platform_reap(state);
    free(state->processes);
    *state = (HostProcesses){0};
}
