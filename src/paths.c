#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif

#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>

wchar_t *text_utf8_to_wide(const char *text)
{
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (!count) {
        errno = EINVAL;
        return NULL;
    }
    wchar_t *wide = malloc((size_t)count * sizeof *wide);
    if (!wide) {
        errno = ENOMEM;
        return NULL;
    }
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, count)) {
        free(wide);
        errno = EINVAL;
        return NULL;
    }
    return wide;
}

wchar_t *path_utf8_to_wide(const char *path)
{
    wchar_t *wide = text_utf8_to_wide(path);
    if (!wide) {
        return NULL;
    }
    for (wchar_t *c = wide; *c; ++c) {
        if (*c == L'/') {
            *c = L'\\';
        }
    }
    return wide;
}

char *path_wide_to_utf8(const wchar_t *wide)
{
    int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, NULL, 0, NULL, NULL);
    if (!count) {
        errno = EINVAL;
        return NULL;
    }
    char *utf8 = malloc((size_t)count);
    if (!utf8) {
        errno = ENOMEM;
        return NULL;
    }
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, utf8, count, NULL, NULL)) {
        free(utf8);
        errno = EINVAL;
        return NULL;
    }
    return utf8;
}

static void use_dos_path(wchar_t *path)
{
    // Resolve relative segments with Win32's ordinary DOS or UNC path parsing.
    if (wcsncmp(path, L"\\\\?\\UNC\\", 8) == 0) {
        memmove(path + 2, path + 8, (wcslen(path + 8) + 1) * sizeof *path);
        path[0] = path[1] = L'\\';
    } else if (wcsncmp(path, L"\\\\?\\", 4) == 0 && path[4] && path[5] == L':') {
        memmove(path, path + 4, (wcslen(path + 4) + 1) * sizeof *path);
    }
}

void path_normalize_unc_server(char *path)
{
    char *server;
    if (strncmp(path, "//?/UNC/", 8) == 0) {
        server = path + 8;
    } else if (strncmp(path, "//", 2) == 0 && strncmp(path, "//?/", 4) != 0 &&
               strncmp(path, "//./", 4) != 0) {
        server = path + 2;
    } else {
        return;
    }
    for (; *server && *server != '/'; ++server) {
        if (*server >= 'A' && *server <= 'Z') *server += 'a' - 'A';
    }
}

char *path_real(const char *path, bool directory)
{
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) {
        return NULL;
    }
    use_dos_path(wide);
    HANDLE handle = CreateFileW(wide, FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD code = handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    free(wide);
    if (handle == INVALID_HANDLE_VALUE) {
        errno = code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND ? ENOENT : EACCES;
        return NULL;
    }
    BY_HANDLE_FILE_INFORMATION info;
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info) ||
        (((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != directory)) {
        CloseHandle(handle);
        errno = EINVAL;
        return NULL;
    }
    DWORD needed = GetFinalPathNameByHandleW(handle, NULL, 0, FILE_NAME_NORMALIZED);
    if (!needed || (size_t)needed > SIZE_MAX / sizeof *wide) {
        CloseHandle(handle);
        errno = EINVAL;
        return NULL;
    }
    wide = malloc((size_t)needed * sizeof *wide);
    if (!wide) {
        CloseHandle(handle);
        errno = ENOMEM;
        return NULL;
    }
    DWORD used = GetFinalPathNameByHandleW(handle, wide, needed, FILE_NAME_NORMALIZED);
    CloseHandle(handle);
    if (!used || used >= needed) {
        free(wide);
        errno = EINVAL;
        return NULL;
    }
    if (used < MAX_PATH) {
        use_dos_path(wide);
    }
    char *utf8 = path_wide_to_utf8(wide);
    free(wide);
    if (!utf8) {
        return NULL;
    }
    for (char *c = utf8; *c; ++c) {
        if (*c == '\\') {
            *c = '/';
        }
    }
    path_normalize_unc_server(utf8);
    return utf8;
}

FILE *path_open_read(const char *path)
{
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) {
        return NULL;
    }
    FILE *file = _wfopen(wide, L"rb");
    free(wide);
    return file;
}
#else
#include <sys/stat.h>

char *path_real(const char *path, bool directory)
{
    char *resolved = realpath(path, NULL);
    if (!resolved) {
        return NULL;
    }
    struct stat status;
    if (stat(resolved, &status) != 0) {
        int error = errno;
        free(resolved);
        errno = error;
        return NULL;
    }
    if (directory ? !S_ISDIR(status.st_mode) : !S_ISREG(status.st_mode)) {
        free(resolved);
        errno = EINVAL;
        return NULL;
    }
    return resolved;
}

FILE *path_open_read(const char *path)
{
    return fopen(path, "rb");
}
#endif

char *path_directory(const char *path)
{
    const char *separator = strrchr(path, '/');
    if (!separator) {
        return path_combine(".", (Text){0});
    }
    size_t length = (size_t)(separator - path);
    if (length == 0 || path[length - 1] == ':') {
        ++length;
    }
    char *directory = malloc(length + 1);
    if (directory) {
        memcpy(directory, path, length);
        directory[length] = '\0';
    }
    return directory;
}

char *path_combine(const char *base, Text tail)
{
    size_t length = strlen(base);
    bool separator = tail.length && length && base[length - 1] != '/';
    if (tail.length > SIZE_MAX - length - (size_t)separator - 1) {
        return NULL;
    }
    char *path = malloc(length + (size_t)separator + tail.length + 1);
    if (!path) {
        return NULL;
    }
    memcpy(path, base, length);
    if (separator) {
        path[length++] = '/';
    }
    if (tail.length) {
        memcpy(path + length, tail.data, tail.length);
    }
    path[length + tail.length] = '\0';
    return path;
}

bool path_contains(const char *base, const char *canonical_path)
{
    size_t length = strlen(base);
    return length && strncmp(base, canonical_path, length) == 0 &&
        (base[length - 1] == '/' || canonical_path[length] == '\0' || canonical_path[length] == '/');
}

static bool drive_prefix(const char *path)
{
    return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':';
}

static size_t path_component_length(const char *start)
{
    const char *slash = strchr(start, '/');
    return slash ? (size_t)(slash - start) : strlen(start);
}

static bool dot_component(const char *start, size_t size)
{
    return (size == 1 && start[0] == '.') || (size == 2 && start[0] == '.' && start[1] == '.');
}

size_t path_root_length(const char *path)
{
    if (drive_prefix(path) && path[2] == '/') {
        return 3;
    }
    if (path[0] != '/') {
        return 0;
    }
    if (path[1] == '/' && path[2] && path[2] != '/') {
        size_t server = path_component_length(path + 2);
        const char *separator = path + 2 + server;
        if (*separator && !dot_component(path + 2, server)) {
            size_t share = path_component_length(separator + 1);
            if (share && !dot_component(separator + 1, share)) {
                return 3 + server + share;
            }
        }
    }
    return 1;
}

const char *path_normalize(Text input, char **result)
{
    *result = NULL;
    if (input.length && memchr(input.data, '\0', input.length)) {
        return "path contains a zero byte";
    }
    if (input.length > SIZE_MAX - 2) {
        return "path is too long";
    }
    char *path = malloc(input.length + 2);
    if (!path) {
        return "out of memory normalizing path";
    }
    for (size_t i = 0; i < input.length; ++i) {
        path[i] = input.data[i] == '\\' ? '/' : input.data[i];
    }
    path[input.length] = '\0';
    if ((drive_prefix(path) && path[2] != '/') || strncmp(path, "//?/", 4) == 0 ||
        strncmp(path, "//./", 4) == 0) {
        free(path);
        return "path requires an ordinary absolute drive or share name";
    }

    size_t root = path_root_length(path), read = root, written = root;
    while (read < input.length) {
        if (path[read] == '/') {
            ++read;
            continue;
        }
        size_t start = read;
        while (read < input.length && path[read] != '/') {
            ++read;
        }
        size_t length = read - start;
        if (length == 1 && path[start] == '.') {
            continue;
        }
        if (length == 2 && path[start] == '.' && path[start + 1] == '.') {
            size_t prior = written;
            while (prior > root && path[prior - 1] != '/') {
                --prior;
            }
            if (prior < written && !dot_component(path + prior, written - prior)) {
                written = prior > root ? prior - 1 : root;
                continue;
            }
            if (root) {
                continue;
            }
        }
        if (written && path[written - 1] != '/') {
            path[written++] = '/';
        }
        memmove(path + written, path + start, length);
        written += length;
    }
    if (!written) {
        path[written++] = '.';
    }
    path[written] = '\0';
    *result = path;
    return NULL;
}

const char *path_join(Text base, Text tail, char **result)
{
    char *head = NULL, *relative = NULL;
    const char *failure = path_normalize(base, &head);
    if (!failure) {
        failure = path_normalize(tail, &relative);
    }
    if (!failure && path_root_length(relative)) {
        *result = relative;
        relative = NULL;
    } else if (!failure) {
        char *joined = path_combine(head, text_from_cstr(relative));
        failure = joined ? path_normalize(text_from_cstr(joined), result) : "out of memory joining paths";
        free(joined);
    }
    free(relative);
    free(head);
    return failure;
}

const char *path_project(const char *root, Text input, char **result)
{
    Text project = text_from_cstr(root);
#ifdef _WIN32
    if (strncmp(root, "//?/UNC/", 8) == 0) {
        char *share = path_combine("//", text_from_cstr(root + 8));
        if (!share) {
            return "out of memory resolving the project share";
        }
        const char *failure = path_join(text_from_cstr(share), input, result);
        free(share);
        return failure;
    }
    if (strncmp(root, "//?/", 4) == 0) {
        project = text_from_cstr(root + 4);
    }
#endif
    return path_join(project, input, result);
}

Text path_basename(const char *path)
{
    size_t root = path_root_length(path);
    if (path[root] == '\0') {
        return (Text){path, root};
    }
    const char *last = strrchr(path + root, '/');
    return text_from_cstr(last ? last + 1 : path + root);
}

Text path_dirname(const char *path)
{
    size_t root = path_root_length(path);
    if (path[root] == '\0') {
        return (Text){path, root};
    }
    const char *last = strrchr(path + root, '/');
    if (last || root) {
        return (Text){path, last ? (size_t)(last - path) : root};
    }
    return text_from_cstr(".");
}

Text path_extension(const char *path)
{
    if (path[path_root_length(path)] == '\0') {
        return (Text){0};
    }
    Text name = path_basename(path);
    const char *dot = strrchr(name.data, '.');
    return dot && dot != name.data && !dot_component(name.data, name.length) ? text_from_cstr(dot + 1) : (Text){0};
}

// Keep the filename and leave room for the reason in the VM diagnostic.
Text path_diagnostic_suffix(Text path, size_t limit)
{
    if (path.length > limit) {
        size_t start = path.length - limit;
        while (start < path.length && ((unsigned char)path.data[start] & 0xc0) == 0x80) {
            ++start;
        }
        return (Text){path.data + start, path.length - start};
    }
    return path;
}

// The path and reason may both be borrowed. Write into a separate diagnostic buffer.
const char *path_format_error(char *out, size_t size, Text path, const char *reason)
{
    size_t used = strlen(reason) + sizeof "...: ";
    Text suffix = path_diagnostic_suffix(path, size > used ? size - used : 0);
    snprintf(out, size, "%s%.*s: %s", path.length == suffix.length ? "" : "...",
             (int)suffix.length, suffix.data, reason);
    return out;
}
