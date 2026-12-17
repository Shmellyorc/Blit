#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#endif

#include "file_system.h"
#include "archive.h"
#include "paths.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <wchar.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

static int io_error(void)
{
    return errno ? errno : EIO;
}

#ifdef _WIN32
static int windows_error(DWORD code)
{
    switch (code) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return ENOENT;
    case ERROR_FILE_EXISTS: case ERROR_ALREADY_EXISTS: return EEXIST;
    case ERROR_ACCESS_DENIED: case ERROR_SHARING_VIOLATION: return EACCES;
    case ERROR_DIR_NOT_EMPTY: return ENOTEMPTY;
    case ERROR_DISK_FULL: return ENOSPC;
    case ERROR_DIRECTORY: return ENOTDIR;
    case ERROR_NOT_SAME_DEVICE: return EXDEV;
    case ERROR_FILENAME_EXCED_RANGE: return ENAMETOOLONG;
    case ERROR_INVALID_NAME: return EINVAL;
    default: return EIO;
    }
}
#endif

static int host_open(const char *path, FileMode mode, bool exclusive, FILE **result)
{
    static const char *const rules[FILE_MODE_COUNT] = {"rb", "wb", "ab", "r+b", "w+b", "a+b"};
#ifdef _WIN32
    const char *rule = exclusive ? (mode == FILE_MODE_WRITE_READ ? "w+bx" : "wbx") : rules[mode];
    wchar_t wide_rule[5];
    size_t i = 0;
    do {
        wide_rule[i] = (wchar_t)rule[i];
    } while (rule[i++]);
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) {
        return io_error();
    }
    FILE *stream = _wfopen(wide, wide_rule);
    int failure = stream ? 0 : io_error();
    free(wide);
    if (stream && GetFileType((HANDLE)_get_osfhandle(_fileno(stream))) != FILE_TYPE_DISK) {
        fclose(stream);
        return EINVAL;
    }
#else
    static const int flags[FILE_MODE_COUNT] = {
        O_RDONLY, O_WRONLY | O_CREAT, O_WRONLY | O_CREAT | O_APPEND,
        O_RDWR, O_RDWR | O_CREAT, O_RDWR | O_CREAT | O_APPEND,
    };
    int fd = open(path, flags[mode] | O_NONBLOCK | O_CLOEXEC | (exclusive ? O_EXCL : 0), 0666);
    if (fd < 0) {
        return io_error();
    }
    struct stat info;
    int failure = fstat(fd, &info) != 0 ? io_error() : !S_ISREG(info.st_mode) ? EINVAL : 0;
    if (!failure && (mode == FILE_MODE_WRITE || mode == FILE_MODE_WRITE_READ) && ftruncate(fd, 0) != 0) {
        failure = io_error();
    }
    FILE *stream = failure ? NULL : fdopen(fd, rules[mode]);
    if (!stream) {
        if (!failure) {
            failure = io_error();
        }
        close(fd);
        if (exclusive) {
            unlink(path);
        }
    }
#endif
    *result = stream;
    return failure;
}

int file_open(const char *path, FileMode mode, FileStream *result)
{
    if ((unsigned)mode >= FILE_MODE_COUNT) {
        return EINVAL;
    }
    FILE *stream = NULL;
    int failure = host_open(path, mode, false, &stream);
    if (!failure) {
        *result = (FileStream){.stream = stream, .mode = mode};
        if (mode == FILE_MODE_APPEND || mode == FILE_MODE_APPEND_READ) {
            failure = file_seek(result, 0, mode == FILE_MODE_APPEND ? SEEK_END : SEEK_SET);
            if (failure) {
                file_close(result);
            }
        }
    }
    return failure;
}

int file_close(FileStream *file)
{
    FILE *stream = file->stream;
    if (file->archive) {
        archive_stream_close(file->archive);
    }
    *file = (FileStream){0};
    if (!stream) {
        return 0;
    }
    errno = 0;
    return fclose(stream) == 0 ? 0 : io_error();
}

static int settle_append_position(FileStream *file)
{
    /* Buffered append writes may leave the reported offset at its old position. */
    return file->mode == FILE_MODE_APPEND || file->mode == FILE_MODE_APPEND_READ ?
           file_flush(file) : 0;
}

int file_seek(FileStream *file, int64_t position, int origin)
{
    if (origin != SEEK_SET && origin != SEEK_CUR && origin != SEEK_END) {
        return EINVAL;
    }
    if (file->archive) {
        return archive_stream_seek(file->archive, position, origin);
    }
    if (origin == SEEK_CUR) {
        int failure = settle_append_position(file);
        if (failure) {
            return failure;
        }
    }
#ifdef _WIN32
    int status = _fseeki64(file->stream, position, origin);
#else
    _Static_assert(sizeof(off_t) >= sizeof(int64_t), "64-bit file offsets required");
    int status = fseeko(file->stream, (off_t)position, origin);
#endif
    if (status) {
        return io_error();
    }
    clearerr(file->stream);
    file->direction = FILE_IDLE;
    return 0;
}

int file_tell(FileStream *file, int64_t *position)
{
    if (file->archive) {
        return archive_stream_tell(file->archive, position);
    }
    int failure = settle_append_position(file);
    if (failure) {
        return failure;
    }
#ifdef _WIN32
    int64_t offset = _ftelli64(file->stream);
#else
    off_t offset = ftello(file->stream);
#endif
    if (offset < 0) {
        return io_error();
    }
    *position = (int64_t)offset;
    return 0;
}

int file_flush(FileStream *file)
{
    if (file->direction != FILE_WRITING) {
        return 0;
    }
    errno = 0;
    return fflush(file->stream) == 0 ? 0 : io_error();
}

static int change_direction(FileStream *file, FileDirection direction)
{
    if ((direction == FILE_READING && (file->mode == FILE_MODE_WRITE || file->mode == FILE_MODE_APPEND)) ||
        (direction == FILE_WRITING && file->mode == FILE_MODE_READ)) {
        return EBADF;
    }
    if (file->direction != FILE_IDLE && file->direction != direction) {
        int failure = file_seek(file, 0, SEEK_CUR);
        if (failure) {
            return failure;
        }
    }
    file->direction = direction;
    return 0;
}

int file_read_into(FileStream *file, uint8_t *bytes, size_t count, size_t *read)
{
    if (file->archive) {
        return archive_stream_read_into(file->archive, bytes, count, read);
    }
    *read = 0;
    int failure = change_direction(file, FILE_READING);
    if (failure || !count) {
        return failure;
    }
    errno = 0;
    *read = fread(bytes, 1, count, file->stream);
    return *read < count && ferror(file->stream) ? io_error() : 0;
}

int file_read(FileStream *file, size_t count, bool to_end, FileBytes *result)
{
    if (file->archive) {
        return archive_stream_read(file->archive, count, to_end, result);
    }
    if (count > FILE_READ_LIMIT) {
        return EFBIG;
    }
    int failure = change_direction(file, FILE_READING);
    FileBytes bytes = {0};
    while (!failure && bytes.count < count) {
        size_t remaining = count - bytes.count;
        size_t chunk = remaining < 16384 ? remaining : 16384;
        if (!reserve(&bytes.data, &bytes.capacity, bytes.count + chunk, 1)) {
            failure = ENOMEM;
            break;
        }
        errno = 0;
        size_t got = fread(bytes.data + bytes.count, 1, chunk, file->stream);
        bytes.count += got;
        if (got < chunk) {
            failure = ferror(file->stream) ? io_error() : 0;
            break;
        }
    }
    if (!failure && to_end && bytes.count == count) {
        errno = 0;
        int extra = fgetc(file->stream);
        if (extra != EOF) {
            ungetc(extra, file->stream);
            failure = EFBIG;
        } else if (ferror(file->stream)) {
            failure = io_error();
        }
    }
    if (failure) {
        free(bytes.data);
    } else {
        if (!bytes.count) {
            free(bytes.data);
            bytes = (FileBytes){0};
        } else if (bytes.capacity / 2 > bytes.count) {
            uint8_t *compact = realloc(bytes.data, bytes.count);
            if (compact) {
                bytes.data = compact;
                bytes.capacity = bytes.count;
            }
        }
        *result = bytes;
    }
    return failure;
}

int file_write(FileStream *file, const uint8_t *bytes, size_t count)
{
    int failure = change_direction(file, FILE_WRITING);
    if (failure || !count) {
        return failure;
    }
    errno = 0;
    return fwrite(bytes, 1, count, file->stream) == count ? 0 : io_error();
}

static int host_info(const char *path, FileInfo *result, bool follow)
{
#ifdef _WIN32
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) {
        return io_error();
    }
    WIN32_FILE_ATTRIBUTE_DATA info;
    BOOL ok = GetFileAttributesExW(wide, GetFileExInfoStandard, &info);
    DWORD code = GetLastError();
    free(wide);
    if (!ok) {
        return windows_error(code);
    }
    uint64_t length = (uint64_t)info.nFileSizeHigh << 32 | info.nFileSizeLow;
    uint64_t ticks = (uint64_t)info.ftLastWriteTime.dwHighDateTime << 32 | info.ftLastWriteTime.dwLowDateTime;
    if (length > INT64_MAX) {
        return EFBIG;
    }
    FileKind kind = !follow && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? FILE_OTHER :
                    (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? FILE_DIRECTORY : FILE_REGULAR;
    int64_t size = (int64_t)length;
    int64_t modified = (int64_t)(ticks / UINT64_C(10000000)) - INT64_C(11644473600);
#else
    struct stat info;
    if ((follow ? stat(path, &info) : lstat(path, &info)) != 0) {
        return io_error();
    }
    FileKind kind = S_ISREG(info.st_mode) ? FILE_REGULAR : S_ISDIR(info.st_mode) ? FILE_DIRECTORY : FILE_OTHER;
    int64_t size = (int64_t)info.st_size;
    int64_t modified = (int64_t)info.st_mtime;
#endif
    *result = (FileInfo){kind, kind == FILE_REGULAR ? size : 0, modified};
    return 0;
}

int file_info(const char *path, FileInfo *result)
{
    return host_info(path, result, true);
}

int file_info_nofollow(const char *path, FileInfo *result)
{
    return host_info(path, result, false);
}

static int name_compare(const void *left, const void *right)
{
    return strcmp(*(char *const *)left, *(char *const *)right);
}

void file_names_destroy(FileNames *names)
{
    for (size_t i = 0; i < names->count; ++i) {
        free(names->data[i]);
    }
    free(names->data);
    *names = (FileNames){0};
}

int file_list(const char *path, FileNames *names)
{
    FileInfo info;
    int failure = file_info(path, &info);
    if (failure || info.kind != FILE_DIRECTORY) {
        return failure ? failure : ENOTDIR;
    }
#ifdef _WIN32
    char *pattern = path_combine(path, text_from_cstr("*"));
    if (!pattern) {
        return ENOMEM;
    }
    wchar_t *wide = path_utf8_to_wide(pattern);
    free(pattern);
    if (!wide) {
        return io_error();
    }
    WIN32_FIND_DATAW entry;
    HANDLE scan = FindFirstFileW(wide, &entry);
    DWORD code = GetLastError();
    free(wide);
    if (scan == INVALID_HANDLE_VALUE) {
        return code == ERROR_FILE_NOT_FOUND ? 0 : windows_error(code);
    }
    do {
        if (wcscmp(entry.cFileName, L".") && wcscmp(entry.cFileName, L"..")) {
            char *name = path_wide_to_utf8(entry.cFileName);
            if (!name || !VECTOR_PUSH(names, name)) {
                failure = name ? ENOMEM : io_error();
                free(name);
                break;
            }
        }
    } while (FindNextFileW(scan, &entry));
    if (!failure && (code = GetLastError()) != ERROR_NO_MORE_FILES) {
        failure = windows_error(code);
    }
    FindClose(scan);
#else
    DIR *scan = opendir(path);
    if (!scan) {
        return io_error();
    }
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(scan);
        if (!entry) {
            failure = errno;
            break;
        }
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
            char *name = strdup(entry->d_name);
            if (!name || !VECTOR_PUSH(names, name)) {
                free(name);
                failure = ENOMEM;
                break;
            }
        }
    }
    closedir(scan);
#endif
    if (failure) {
        file_names_destroy(names);
    } else if (names->count > 1) {
        qsort(names->data, names->count, sizeof *names->data, name_compare);
    }
    return failure;
}

int file_mkdir_new(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) {
        return io_error();
    }
    BOOL ok = CreateDirectoryW(wide, NULL);
    DWORD code = GetLastError();
    free(wide);
    int failure = ok ? 0 : windows_error(code);
#else
    int failure = mkdir(path, 0777) == 0 ? 0 : io_error();
#endif
    return failure;
}

static int make_directory(const char *path)
{
    int failure = file_mkdir_new(path);
    if (failure == EEXIST) {
        FileInfo info;
        if (file_info(path, &info) == 0 && info.kind == FILE_DIRECTORY) {
            return 0;
        }
    }
    return failure;
}

int file_mkdir(const char *path, bool parents)
{
    if (!parents) {
        return make_directory(path);
    }
    char *copy = path_combine(path, (Text){0});
    if (!copy) {
        return ENOMEM;
    }
    int failure = 0;
    char *parts = copy + path_root_length(copy);
    for (char *c = parts; *c; ++c) {
        if (*c == '/' && c != parts) {
            *c = '\0';
            failure = make_directory(copy);
            *c = '/';
            if (failure) {
                break;
            }
        }
    }
    if (!failure) {
        failure = make_directory(copy);
    }
    free(copy);
    return failure;
}

int file_remove(const char *path)
{
#ifdef _WIN32
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) {
        return io_error();
    }
    DWORD attributes = GetFileAttributesW(wide);
    BOOL ok = attributes != INVALID_FILE_ATTRIBUTES &&
              ((attributes & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(wide) : DeleteFileW(wide));
    DWORD code = GetLastError();
    free(wide);
    return ok ? 0 : windows_error(code);
#else
    return remove(path) == 0 ? 0 : io_error();
#endif
}

int file_move(const char *from, const char *to)
{
#ifdef _WIN32
    wchar_t *a = path_utf8_to_wide(from);
    wchar_t *b = a ? path_utf8_to_wide(to) : NULL;
    if (!b) {
        int failure = io_error();
        free(a);
        return failure;
    }
    BOOL ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
    DWORD code = GetLastError();
    free(b);
    free(a);
    return ok ? 0 : windows_error(code);
#else
    return rename(from, to) == 0 ? 0 : io_error();
#endif
}

int file_stage(const char *destination, StagedFile *staged)
{
    const char *separator = strrchr(destination, '/');
    unsigned long process;
#ifdef _WIN32
    process = (unsigned long)GetCurrentProcessId();
    const char *backslash = strrchr(destination, '\\');
    if (backslash && (!separator || backslash > separator)) {
        separator = backslash;
    }
#else
    process = (unsigned long)getpid();
#endif
    size_t prefix = separator ? (size_t)(separator - destination) + 1 : 0;
#ifdef _WIN32
    // Drive-relative names use the current directory of the specified drive.
    if (!prefix && destination[0] && destination[1] == ':') {
        prefix = 2;
    }
#endif
    if (prefix > SIZE_MAX - 64) {
        return ENAMETOOLONG;
    }
    size_t capacity = prefix + 64;
    char *temporary = malloc(capacity);
    if (!temporary) {
        return ENOMEM;
    }
    memcpy(temporary, destination, prefix);
    int failure = EEXIST;
    FILE *stream = NULL;
    static atomic_uint sequence;
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        unsigned number = atomic_fetch_add_explicit(&sequence, 1, memory_order_relaxed);
        snprintf(temporary + prefix, capacity - prefix,
                 ".blit-write-%lu-%u", process, number);
        failure = host_open(temporary, FILE_MODE_WRITE_READ, true, &stream);
        if (failure != EEXIST) {
            break;
        }
    }
    if (failure) {
        free(temporary);
    } else {
        *staged = (StagedFile){{.stream = stream, .mode = FILE_MODE_WRITE_READ}, temporary};
    }
    return failure;
}

int file_commit(StagedFile *staged, const char *destination)
{
    int failure = file_close(&staged->file);
    if (!failure) {
        failure = file_move(staged->name, destination);
    }
    if (!failure) {
        free(staged->name);
        staged->name = NULL;
    }
    return failure;
}

int file_commit_new(StagedFile *staged, const char *destination)
{
    int failure = file_close(&staged->file);
    if (failure) {
        return failure;
    }
#ifdef _WIN32
    wchar_t *from = path_utf8_to_wide(staged->name);
    wchar_t *to = from ? path_utf8_to_wide(destination) : NULL;
    if (!to) {
        failure = io_error();
    } else if (!MoveFileExW(from, to, 0)) {
        failure = windows_error(GetLastError());
    }
    free(to);
    free(from);
    if (!failure) {
        free(staged->name);
        staged->name = NULL;
    }
#else
    if (link(staged->name, destination) != 0) {
        return io_error();
    }
    if (unlink(staged->name) == 0) {
        free(staged->name);
        staged->name = NULL;
    }
#endif
    return failure;
}

void file_discard(StagedFile *staged)
{
    file_close(&staged->file);
    if (staged->name) {
        file_remove(staged->name);
        free(staged->name);
        staged->name = NULL;
    }
}

int file_copy(FileStream *input, const char *to)
{
    StagedFile staged;
    int failure = file_stage(to, &staged);
    if (failure) {
        file_close(input);
        return failure;
    }
    failure = file_transfer(input, &staged.file);
    int close_error = file_close(input);
    if (!failure) {
        failure = close_error ? close_error : file_commit(&staged, to);
    }
    file_discard(&staged);
    return failure;
}

int file_transfer(FileStream *input, FileStream *output)
{
    uint8_t block[32768];
    for (;;) {
        size_t count;
        int error = file_read_into(input, block, sizeof block, &count);
        if (error || !count) {
            return error;
        }
        error = file_write(output, block, count);
        if (error) {
            return error;
        }
    }
}

int file_make_executable(FileStream *file)
{
    if (!file->stream) {
        return EBADF;
    }
#ifdef _WIN32
    return 0;
#else
    return fchmod(fileno(file->stream), S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH) == 0 ? 0 : io_error();
#endif
}

int file_replace_bytes(const char *path, const uint8_t *data, size_t size)
{
    StagedFile staged;
    int failure = file_stage(path, &staged);
    if (failure) {
        return failure;
    }
    failure = file_write(&staged.file, data, size);
    if (!failure) {
        failure = file_commit(&staged, path);
    }
    file_discard(&staged);
    return failure;
}

char *file_project_asset_path(const char *root, Text name)
{
    if (!archive_path_valid(name)) {
        errno = EINVAL;
        return NULL;
    }
    char *joined = path_combine(root, name);
    if (!joined) {
        errno = ENOMEM;
        return NULL;
    }
    FileInfo info;
    int error = file_info_nofollow(joined, &info);
    if (!error && info.kind != FILE_REGULAR) {
        error = EINVAL;
    }
    char *actual = error ? NULL : path_real(joined, false);
    if (actual && strcmp(joined, actual) != 0) {
        free(actual);
        actual = NULL;
        error = EINVAL;
    }
    free(joined);
    if (error) {
        errno = error;
    }
    return actual;
}

int file_userdata(Text game, char **result)
{
    if (!game.length || game.length > 120 || game.data[0] == '.' || game.data[game.length - 1] == '.') {
        return EINVAL;
    }
    for (size_t i = 0; i < game.length; ++i) {
        char c = game.data[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-')) {
            return EINVAL;
        }
    }
    char *base = NULL;
#ifdef _WIN32
    const wchar_t *directory = _wgetenv(L"LOCALAPPDATA");
    char *utf8 = directory ? path_wide_to_utf8(directory) : NULL;
    if (utf8) {
        path_normalize(text_from_cstr(utf8), &base);
        free(utf8);
    }
#else
    const char *home = getenv("HOME");
#ifdef __APPLE__
    if (home && home[0] == '/') {
        path_join(text_from_cstr(home), text_from_cstr("Library/Application Support"), &base);
    }
#else
    const char *xdg = getenv("XDG_DATA_HOME");
    if (xdg && xdg[0] == '/') {
        path_normalize(text_from_cstr(xdg), &base);
    } else if (home && home[0] == '/') {
        path_join(text_from_cstr(home), text_from_cstr(".local/share"), &base);
    }
#endif
#endif
    if (!base || !path_root_length(base)) {
        free(base);
        return ENOENT;
    }
    char *path = NULL;
    const char *failure = path_join(text_from_cstr(base), game, &path);
    free(base);
    if (failure) {
        return ENOMEM;
    }
    *result = path;
    return 0;
}
