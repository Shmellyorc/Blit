#ifdef __linux__
#define _GNU_SOURCE
#elif defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#endif

#include "file_system.h"
#include "archive.h"
#include "paths.h"

#include <SDL3/SDL_atomic.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>
#include <fcntl.h>
#include <io.h>
#include <wchar.h>
#else
#ifdef __linux__
#include <sys/xattr.h>
#elif defined(__APPLE__)
#include <sys/acl.h>
#endif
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
    return file_read_interruptible(file, count, to_end, NULL, result);
}

int file_read_interruptible(FileStream *file, size_t count, bool to_end, SDL_AtomicInt *canceled,
                            FileBytes *result)
{
    if (canceled && SDL_GetAtomicInt(canceled)) {
        return ECANCELED;
    }
    if (file->archive) {
        return archive_stream_read(file->archive, count, to_end, canceled, result);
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
        if (got < chunk && ferror(file->stream)) {
            failure = io_error();
            break;
        }
        if (canceled && SDL_GetAtomicInt(canceled)) {
            failure = ECANCELED;
            break;
        }
        if (got < chunk) {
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

#ifdef _WIN32
typedef struct {
    PSECURITY_DESCRIPTOR descriptor;
    PSID owner, group;
    PACL dacl, label;
    bool protected;
} FilePolicy;

struct FileAccess {
    HANDLE original, output;
    BY_HANDLE_FILE_INFORMATION before;
    FILE_BASIC_INFO basic;
    FilePolicy policy;
    bool published;
};

static int stage_policy(HANDLE handle, FilePolicy *policy)
{
    DWORD code = GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
                                 DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION, &policy->owner, &policy->group,
                                 &policy->dacl, &policy->label, &policy->descriptor);
    if (code != ERROR_SUCCESS) return windows_error(code);
    SECURITY_DESCRIPTOR_CONTROL control;
    DWORD revision;
    if (!GetSecurityDescriptorControl(policy->descriptor, &control, &revision) ||
        !(control & SE_DACL_PRESENT) || !policy->owner || !policy->group) return EACCES;
    policy->protected = (control & SE_DACL_PROTECTED) != 0;
    return 0;
}

static bool same_acl(PACL a, PACL b)
{
    if (!a || !b) return a == b;
    if (a->AceCount != b->AceCount) return false;
    for (DWORD i = 0; i < a->AceCount; ++i) {
        void *left, *right;
        if (!GetAce(a, i, &left) || !GetAce(b, i, &right)) return false;
        WORD size = ((ACE_HEADER *)left)->AceSize;
        if (size != ((ACE_HEADER *)right)->AceSize || memcmp(left, right, size)) return false;
    }
    return true;
}

static int stage_verify_policy(HANDLE handle, const FilePolicy *expected, bool private_stage)
{
    FilePolicy actual = {0};
    int failure = stage_policy(handle, &actual);
    if (!failure && (!EqualSid(actual.owner, expected->owner) || !EqualSid(actual.group, expected->group) ||
                     !same_acl(actual.label, expected->label))) failure = EACCES;
    if (!failure && private_stage) {
        if (!actual.protected || !actual.dacl || actual.dacl->AceCount) failure = EACCES;
    } else if (!failure && (actual.protected != expected->protected || !same_acl(actual.dacl, expected->dacl))) {
        failure = EACCES;
    }
    LocalFree(actual.descriptor);
    return failure;
}

static int stage_protect(HANDLE output)
{
    ACL empty;
    if (!InitializeAcl(&empty, sizeof empty, ACL_REVISION)) return EACCES;
    DWORD code = SetSecurityInfo(output, SE_FILE_OBJECT,
                                 DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                 NULL, NULL, &empty, NULL);
    return code == ERROR_SUCCESS ? 0 : windows_error(code);
}

static int stage_original(const char *path, HANDLE *handle, BY_HANDLE_FILE_INFORMATION *info, FILE_BASIC_INFO *basic)
{
    wchar_t *wide = path_utf8_to_wide(path);
    if (!wide) return io_error();
    HANDLE file = CreateFileW(wide, READ_CONTROL | FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD code = GetLastError();
    free(wide);
    if (file == INVALID_HANDLE_VALUE) return code == ERROR_FILE_NOT_FOUND ? 0 : windows_error(code);
    *handle = file;
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, info) ||
        !GetFileInformationByHandleEx(file, FileBasicInfo, basic, sizeof *basic) ||
        (info->dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY |
                                  FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_ENCRYPTED))) return EACCES;
    return 0;
}

static int stage_inspect(struct FileAccess *access, const char *destination, char *parent)
{
    // As with a world-writable Unix directory, reject obvious public
    // grants. The caller must still trust the other principals with access.
    wchar_t *directory = path_utf8_to_wide(*parent ? parent : ".");
    if (!directory) return io_error();
    size_t count = wcslen(directory);
    if (count > 3 && directory[count - 1] == L'\\') directory[count - 1] = 0;
    PSECURITY_DESCRIPTOR descriptor = NULL;
    PACL acl = NULL;
    DWORD code = GetNamedSecurityInfoW(directory, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
                                       NULL, NULL, &acl, NULL, &descriptor);
    free(directory);
    if (code != ERROR_SUCCESS) return windows_error(code);
    bool unsafe = !acl;
    for (DWORD i = 0; !unsafe && i < acl->AceCount; ++i) {
        void *entry;
        if (!GetAce(acl, i, &entry)) {
            unsafe = true;
            break;
        }
        ACCESS_ALLOWED_ACE *ace = entry;
        if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE || (ace->Header.AceFlags & INHERIT_ONLY_ACE)) continue;
        DWORD write = GENERIC_ALL | GENERIC_WRITE | WRITE_DAC | WRITE_OWNER | FILE_ADD_FILE | FILE_DELETE_CHILD;
        unsafe = (ace->Mask & write) && (IsWellKnownSid(&ace->SidStart, WinWorldSid) ||
                                         IsWellKnownSid(&ace->SidStart, WinAnonymousSid));
    }
    LocalFree(descriptor);
    if (unsafe) return EACCES;
    // Alternate data streams do not identify independently replaceable files.
    const char *name = destination[0] && destination[1] == ':' ? destination + 2 : destination;
    size_t length = strlen(name);
    if (!length || strchr(name, ':') || name[length - 1] == '.' || name[length - 1] == ' ') return EINVAL;
    int failure = stage_original(destination, &access->original, &access->before, &access->basic);
    if (!failure && access->original) failure = stage_policy(access->original, &access->policy);
    return failure;
}

static int stage_open(struct FileAccess *access, char *name, FILE **stream)
{
    wchar_t *wide = path_utf8_to_wide(name);
    if (!wide) return io_error();
    HANDLE output = CreateFileW(wide, GENERIC_READ | GENERIC_WRITE | DELETE | WRITE_DAC, 0, NULL,
                                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD code = GetLastError();
    free(wide);
    if (output == INVALID_HANDLE_VALUE) return windows_error(code);
    access->output = output;
    // Abandoned streams should disappear even if the writer exits before
    // file_discard. Cancel deletion only when ready to publish.
    FILE_DISPOSITION_INFO remove_file = {TRUE};
    if (!SetFileInformationByHandle(output, FileDispositionInfo, &remove_file, sizeof remove_file)) {
        return windows_error(GetLastError());
    }
    // Remember normal creation permissions before making the empty file
    // private. Keep an exclusive handle until after the rename.
    if (!access->original) {
        int failure = stage_policy(output, &access->policy);
        if (failure) return failure;
    }
    int failure = stage_protect(output);
    if (!failure) failure = stage_verify_policy(output, &access->policy, true);
    if (failure) return failure;
    HANDLE copy;
    HANDLE process = GetCurrentProcess();
    if (!DuplicateHandle(process, output, process, &copy, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        return windows_error(GetLastError());
    }
    int fd = _open_osfhandle((intptr_t)copy, _O_BINARY | _O_RDWR | _O_NOINHERIT);
    if (fd < 0) {
        CloseHandle(copy);
        return io_error();
    }
    *stream = _fdopen(fd, "w+b");
    if (!*stream) {
        _close(fd);
        return io_error();
    }
    return 0;
}

static int stage_recheck(struct FileAccess *access, const char *destination)
{
    HANDLE handle = NULL;
    BY_HANDLE_FILE_INFORMATION info;
    FILE_BASIC_INFO basic;
    int failure = stage_original(destination, &handle, &info, &basic);
    if (!failure && (!handle || info.dwVolumeSerialNumber != access->before.dwVolumeSerialNumber ||
                     info.nFileIndexHigh != access->before.nFileIndexHigh ||
                     info.nFileIndexLow != access->before.nFileIndexLow ||
                     basic.ChangeTime.QuadPart != access->basic.ChangeTime.QuadPart ||
                     basic.LastWriteTime.QuadPart != access->basic.LastWriteTime.QuadPart ||
                     info.nFileSizeHigh != access->before.nFileSizeHigh ||
                     info.nFileSizeLow != access->before.nFileSizeLow)) failure = EBUSY;
    if (!failure) failure = stage_verify_policy(handle, &access->policy, false);
    if (handle) CloseHandle(handle);
    return failure;
}

static int stage_publish(StagedFile *staged, const char *destination, bool create)
{
    struct FileAccess *access = staged->access;
    bool replace = !create && access->original;
    int failure = file_close(&staged->file);
    if (failure) return failure;
    if (create && access->original) return EEXIST;
    wchar_t *wide = path_utf8_to_wide(destination);
    if (!wide) return io_error();
    wchar_t *absolute = _wfullpath(NULL, wide, 0);
    free(wide);
    if (!absolute) return io_error();
    size_t bytes = wcslen(absolute) * sizeof(wchar_t);
    size_t size = sizeof(FILE_RENAME_INFO) + bytes;
    FILE_RENAME_INFO *rename_info = calloc(1, size);
    if (!rename_info) {
        free(absolute);
        return ENOMEM;
    }
    rename_info->ReplaceIfExists = replace;
    rename_info->FileNameLength = (DWORD)bytes;
    memcpy(rename_info->FileName, absolute, bytes);
    free(absolute);
    FilePolicy *policy = &access->policy;
    DWORD control = policy->protected ? PROTECTED_DACL_SECURITY_INFORMATION : UNPROTECTED_DACL_SECURITY_INFORMATION;
    DWORD code = SetSecurityInfo(access->output, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | control,
                                 NULL, NULL, policy->dacl, NULL);
    if (code != ERROR_SUCCESS) failure = windows_error(code);
    if (!failure) failure = stage_verify_policy(access->output, policy, false);
    if (!failure && replace) {
        failure = stage_recheck(access, destination);
        // Windows refuses a standard rename over an open target even
        // when our own inspection handle shares delete access.
        CloseHandle(access->original);
        access->original = NULL;
    }
    FILE_DISPOSITION_INFO keep_file = {FALSE};
    if (!failure && !SetFileInformationByHandle(access->output, FileDispositionInfo, &keep_file, sizeof keep_file)) {
        failure = windows_error(GetLastError());
    }
    if (!failure && !SetFileInformationByHandle(access->output, FileRenameInfo, rename_info, (DWORD)size)) {
        failure = windows_error(GetLastError());
    }
    free(rename_info);
    access->published = !failure;
    return failure;
}

static void stage_release(struct FileAccess *access)
{
    if (access->output) {
        if (!access->published) {
            FILE_DISPOSITION_INFO remove_file = {TRUE};
            if (!SetFileInformationByHandle(access->output, FileDispositionInfo, &remove_file, sizeof remove_file)) {
                // If deletion fails, leave any surviving temporary private.
                stage_protect(access->output);
            }
        }
        CloseHandle(access->output);
    }
    if (access->original) CloseHandle(access->original);
    LocalFree(access->policy.descriptor);
}
#else
struct FileAccess {
    int original;
    struct stat before;
    char *directory;
};

static int stage_inspect(struct FileAccess *access, const char *destination, char *parent)
{
    access->original = -1;
    struct stat info;
    if (stat(*parent ? parent : ".", &info)) return io_error();
#ifndef __EMSCRIPTEN__
    if ((info.st_mode & S_IWOTH) && !(info.st_mode & 01000)) return EACCES;
#endif
    if (lstat(destination, &info)) return errno == ENOENT ? 0 : io_error();
    if (!S_ISREG(info.st_mode) || (info.st_mode & 07000)) return EACCES;
    // Pin the inode, including on Linux files without read permission.
#ifdef __linux__
    int flags = O_PATH;
#elif defined(__APPLE__)
    int flags = O_EVTONLY;
#else
    int flags = O_RDONLY;
#endif
    access->original = open(destination, flags | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (access->original < 0 || fstat(access->original, &access->before)) return io_error();
    if (info.st_dev != access->before.st_dev || info.st_ino != access->before.st_ino ||
        info.st_mode != access->before.st_mode) return EBUSY;
    return 0;
}

static int stage_open(struct FileAccess *access, char *name, FILE **stream)
{
    // A private sibling directory keeps even an inherited default ACL private
    // during the write. New files still get the usual umask and default ACL.
    if (mkdir(name, 0700)) return io_error();
    int failure = 0;
    struct stat info;
    if (lstat(name, &info)) failure = io_error();
    else if (!S_ISDIR(info.st_mode) || info.st_uid != geteuid() || (info.st_mode & 0077)) failure = EACCES;
    else if ((info.st_mode & 0700) != 0700 && chmod(name, 0700)) failure = io_error();
#ifdef __APPLE__
    // macOS inherited grants can bypass mode bits. Do not strip them
    // from a new file or allow them to expose a partially written file.
    if (!failure) {
        acl_t acl = acl_get_file(name, ACL_TYPE_EXTENDED);
        if (acl) {
            acl_entry_t entry;
            if (acl_get_entry(acl, ACL_FIRST_ENTRY, &entry) == 0) failure = EACCES;
            acl_free(acl);
        } else if (errno != ENOENT) failure = io_error();
    }
#endif
    if (!failure && !(access->directory = strdup(name))) failure = ENOMEM;
    if (!failure) {
        strcat(name, "/data");
        failure = host_open(name, FILE_MODE_WRITE_READ, true, stream);
    }
    if (failure) {
        rmdir(access->directory ? access->directory : name);
        free(access->directory);
        access->directory = NULL;
    }
    return failure;
}

#ifdef __linux__
// Copy the access ACL exactly, including masked named entries. Remove
// inherited entries when the old file had only mode bits.
static int stage_acl(const char *path, int fd)
{
    const char *key = "system.posix_acl_access";
    ssize_t size = lgetxattr(path, key, NULL, 0);
    if (size < 0) {
        if (errno != ENODATA && errno != ENOTSUP) return io_error();
        if (fremovexattr(fd, key) && errno != ENODATA && errno != ENOTSUP) return io_error();
        return 0;
    }
    if (!size) return EACCES;
    void *acl = malloc((size_t)size);
    if (!acl) return ENOMEM;
    int failure = 0;
    if (lgetxattr(path, key, acl, (size_t)size) != size) failure = EBUSY;
    else if (fsetxattr(fd, key, acl, (size_t)size, 0)) failure = io_error();
    free(acl);
    return failure;
}
#endif

static int stage_permissions(StagedFile *staged, const char *destination)
{
    const struct stat *old = &staged->access->before;
    int fd = fileno(staged->file.stream);
    struct stat info;
    if (fflush(staged->file.stream) || fstat(fd, &info)) return io_error();
    if (info.st_uid != old->st_uid) return EACCES;
    if (info.st_gid != old->st_gid && fchown(fd, (uid_t)-1, old->st_gid)) return io_error();
    if (fchmod(fd, old->st_mode & 0777)) return io_error();
#ifdef __linux__
    int failure = stage_acl(destination, fd);
    if (failure) return failure;
    // A different mandatory access label could weaken access even with
    // identical Unix permissions. Do not attempt to relabel the file.
    char original[4096], replacement[4096];
    ssize_t length = lgetxattr(destination, "security.selinux", original, sizeof original);
    if (length < 0 && errno != ENODATA && errno != ENOTSUP) return io_error();
    ssize_t changed = fgetxattr(fd, "security.selinux", replacement, sizeof replacement);
    if (changed < 0 && errno != ENODATA && errno != ENOTSUP) return io_error();
    if (length != changed || (length > 0 && memcmp(original, replacement, (size_t)length))) return EACCES;
#elif defined(__APPLE__)
    acl_t acl = acl_get_fd_np(staged->access->original, ACL_TYPE_EXTENDED);
    if (!acl && errno != ENOENT) return io_error();
    int failure = acl && acl_set_fd_np(fd, acl, ACL_TYPE_EXTENDED) ? io_error() : 0;
    if (acl) acl_free(acl);
    if (failure) return failure;
#else
    (void)destination;
#endif
    if (fstat(fd, &info)) return io_error();
    return info.st_uid == old->st_uid && info.st_gid == old->st_gid && info.st_mode == old->st_mode ? 0 : EACCES;
}

static int stage_publish(StagedFile *staged, const char *destination, bool create)
{
    const struct stat *old = &staged->access->before;
    bool replace = !create && staged->access->original >= 0;
    int failure = replace ? stage_permissions(staged, destination) : 0;
    int closed = file_close(&staged->file);
    if (failure || closed) return failure ? failure : closed;
    struct stat current;
    if (replace) {
        if (lstat(destination, &current)) return io_error();
#ifdef __APPLE__
        bool same_time = old->st_ctimespec.tv_nsec == current.st_ctimespec.tv_nsec;
#else
        bool same_time = old->st_ctim.tv_nsec == current.st_ctim.tv_nsec;
#endif
        if (current.st_dev != old->st_dev || current.st_ino != old->st_ino ||
            current.st_mode != old->st_mode || current.st_uid != old->st_uid || current.st_gid != old->st_gid ||
            current.st_ctime != old->st_ctime || current.st_size != old->st_size || !same_time) return EBUSY;
        return file_move(staged->name, destination);
    }
#ifdef __EMSCRIPTEN__
    // The browser's private virtual filesystem runs this call synchronously.
    if (!lstat(destination, &current)) return EEXIST;
    return errno == ENOENT ? file_move(staged->name, destination) : io_error();
#else
    // link never replaces a concurrently created name.
    return link(staged->name, destination) == 0 ? 0 : io_error();
#endif
}

static void stage_release(struct FileAccess *access)
{
    if (access->original >= 0) close(access->original);
    if (access->directory) rmdir(access->directory);
    free(access->directory);
}
#endif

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
    if (prefix > SIZE_MAX - 80) {
        return ENAMETOOLONG;
    }
    size_t capacity = prefix + 80;
    char *temporary = malloc(capacity);
    if (!temporary) {
        return ENOMEM;
    }
    memcpy(temporary, destination, prefix);
    struct FileAccess *access = calloc(1, sizeof *access);
    if (!access) {
        free(temporary);
        return ENOMEM;
    }
    temporary[prefix] = 0;
    int failure = stage_inspect(access, destination, temporary);
    FILE *stream = NULL;
    static atomic_uint sequence;
    if (!failure) {
        failure = EEXIST;
        for (unsigned attempt = 0; attempt < 100 && failure == EEXIST; ++attempt) {
            unsigned number = atomic_fetch_add_explicit(&sequence, 1, memory_order_relaxed);
            snprintf(temporary + prefix, capacity - prefix, ".blit-write-%lu-%u", process, number);
#ifdef _WIN32
            if (_stricmp(temporary + prefix, destination + prefix)) failure = stage_open(access, temporary, &stream);
#else
            if (strcmp(temporary, destination)) failure = stage_open(access, temporary, &stream);
#endif
        }
    }
    if (failure) {
        stage_release(access);
        free(access);
        free(temporary);
    } else {
        *staged = (StagedFile){{.stream = stream, .mode = FILE_MODE_WRITE_READ}, temporary, access};
    }
    return failure;
}

int file_commit(StagedFile *staged, const char *destination)
{
    int failure = stage_publish(staged, destination, false);
    if (!failure) file_discard(staged);
    return failure;
}

int file_commit_new(StagedFile *staged, const char *destination)
{
    int failure = stage_publish(staged, destination, true);
    if (!failure) file_discard(staged);
    return failure;
}

void file_discard(StagedFile *staged)
{
    file_close(&staged->file);
    if (staged->access) {
#ifndef _WIN32
        unlink(staged->name);
#endif
        stage_release(staged->access);
        free(staged->access);
        free(staged->name);
        *staged = (StagedFile){0};
    }
}

static int transfer(FileStream *input, FileStream *output, bool *source_error)
{
    uint8_t block[32768];
    for (;;) {
        size_t count;
        int error = file_read_into(input, block, sizeof block, &count);
        if (error && source_error) {
            *source_error = true;
        }
        if (error || !count) {
            return error;
        }
        error = file_write(output, block, count);
        if (error) {
            return error;
        }
    }
}

int file_transfer(FileStream *input, FileStream *output)
{
    return transfer(input, output, NULL);
}

int file_copy(FileStream *input, const char *to, bool *source_error)
{
    if (source_error) {
        *source_error = false;
    }
    StagedFile staged;
    int failure = file_stage(to, &staged);
    if (failure) {
        file_close(input);
        return failure;
    }
    failure = transfer(input, &staged.file, source_error);
    int close_error = file_close(input);
    if (!failure && close_error) {
        if (source_error) {
            *source_error = true;
        }
        failure = close_error;
    } else if (!failure) {
        failure = file_commit(&staged, to);
    }
    file_discard(&staged);
    return failure;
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

#define USERDATA_ID_LIMIT 120

int file_userdata(Text game, char **result)
{
    if (!game.length || game.length > USERDATA_ID_LIMIT || game.data[0] == '.' || game.data[game.length - 1] == '.') {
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
#ifdef __EMSCRIPTEN__
    // The browser launcher selects the project's mounted save directory
    // before starting the player. Keep relative saves at its root.
    char *root = path_real(".", true);
    if (!root) return io_error();
    base = path_combine(root, text_from_cstr(".blit-userdata"));
    free(root);
    if (!base) return ENOMEM;
    // A raw ID such as __proto__ can disappear from the browser
    // filesystem's directory listing and never reach IndexedDB.
    char segment[3 + USERDATA_ID_LIMIT] = {'i', 'd', '-'};
    memcpy(segment + 3, game.data, game.length);
    game = (Text){segment, 3 + game.length};
#elif defined(_WIN32)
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
