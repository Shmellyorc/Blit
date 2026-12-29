#include "vfs.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { VFS_MOUNT_LIMIT = 256 };

struct VfsMount {
    Archive *archive;
    Text prefix;
    int64_t id;
    bool overlay;
};

typedef enum { VFS_DISK, VFS_FILE, VFS_DIRECTORY, VFS_MISSING, VFS_BLOCKED } LocationKind;

typedef struct {
    LocationKind kind;
    Archive *archive;
    Text name;
    FileInfo info;
} Location;

const char *vfs_init(Vfs *vfs, const char *project_root)
{
    return path_project(project_root, text_from_cstr("."), &vfs->root);
}

void vfs_destroy(Vfs *vfs)
{
    for (size_t i = 0; i < vfs->count; ++i) {
        archive_release(vfs->mounts[i].archive);
        free((char *)vfs->mounts[i].prefix.data);
    }
    free(vfs->mounts);
    free(vfs->root);
    *vfs = (Vfs){0};
}

const char *vfs_mount(Vfs *vfs, Archive *archive, Text location, bool overlay, int64_t *id)
{
    if (!archive_ready(archive)) {
        return "archive must be finalized or opened before mounting";
    }
    if (vfs->count == VFS_MOUNT_LIMIT || vfs->last_id == INT64_MAX) {
        return "virtual filesystem mount limit exceeded";
    }
    char *path = NULL;
    const char *error = path_normalize(location, &path);
    if (error) {
        return error;
    }
    Text prefix = text_from_cstr(path);
    if (text_equal(prefix, text_from_cstr("."))) {
        prefix.length = 0;
    } else if (!archive_path_valid(prefix)) {
        free(path);
        return "archive mount path must stay inside the project";
    }
    if (!overlay) {
        for (size_t i = 0; i < vfs->count; ++i) {
            if (text_equal(prefix, vfs->mounts[i].prefix)) {
                free(path);
                return "archive mount path already exists; an explicit overlay is required";
            }
        }
    }
    if (!reserve(&vfs->mounts, &vfs->capacity, vfs->count + 1, sizeof *vfs->mounts)) {
        free(path);
        return "out of memory creating archive mount";
    }
    archive_retain(archive);
    *id = ++vfs->last_id;
    vfs->mounts[vfs->count++] = (VfsMount){archive, prefix, *id, overlay};
    return NULL;
}

const char *vfs_mount_base(Vfs *vfs, Archive *archive)
{
    if (vfs->count) {
        return "the base archive must be mounted first";
    }
    int64_t id;
    const char *error = vfs_mount(vfs, archive, text_from_cstr("."), true, &id);
    if (!error) {
        vfs->mounts[0].id = 0;
        vfs->last_id = 0;
    }
    return error;
}

bool vfs_unmount(Vfs *vfs, int64_t id)
{
    if (id <= 0) {
        return false;
    }
    for (size_t i = 0; i < vfs->count; ++i) {
        if (vfs->mounts[i].id == id) {
            archive_release(vfs->mounts[i].archive);
            free((char *)vfs->mounts[i].prefix.data);
            --vfs->count;
            memmove(vfs->mounts + i, vfs->mounts + i + 1, (vfs->count - i) * sizeof *vfs->mounts);
            return true;
        }
    }
    return false;
}

static bool project_path(const Vfs *vfs, const char *path, Text *relative)
{
    if (!vfs->count || !path_contains(vfs->root, path)) {
        return false;
    }
    const char *suffix = path + strlen(vfs->root);
    *relative = text_from_cstr(*suffix == '/' ? suffix + 1 : suffix);
    return true;
}

static bool match_prefix(Text prefix, Text path, Text *suffix)
{
    if (!prefix.length) {
        *suffix = path;
        return true;
    }
    if (prefix.length > path.length || memcmp(path.data, prefix.data, prefix.length) != 0) {
        return false;
    }
    size_t start = prefix.length;
    if (start < path.length) {
        if (path.data[start] != '/') {
            return false;
        }
        ++start;
    }
    *suffix = (Text){path.data + start, path.length - start};
    return true;
}

static bool file_ancestor(const Archive *archive, Text name)
{
    for (size_t i = 0; i < name.length; ++i) {
        if (name.data[i] == '/') {
            FileInfo info;
            if (archive_info(archive, (Text){name.data, i}, &info) && info.kind == FILE_REGULAR) {
                return true;
            }
        }
    }
    return false;
}

static Location locate(const Vfs *vfs, Text path)
{
    Location location = {0};
    size_t specificity = 0;
    bool mount_below = false;
    for (size_t i = 0; i < vfs->count; ++i) {
        const VfsMount *mount = &vfs->mounts[i];
        Text inner;
        if (mount->prefix.length >= specificity && match_prefix(mount->prefix, path, &inner)) {
            FileInfo info;
            if (archive_info(mount->archive, inner, &info)) {
                LocationKind kind = info.kind == FILE_REGULAR ? VFS_FILE : VFS_DIRECTORY;
                location = (Location){kind, mount->archive, inner, info};
                specificity = mount->prefix.length;
            } else {
                bool blocked = file_ancestor(mount->archive, inner);
                if (!mount->overlay || blocked) {
                    location = (Location){.kind = blocked ? VFS_BLOCKED : VFS_MISSING};
                    specificity = mount->prefix.length;
                }
            }
        }
        if (!mount_below && mount->prefix.length > path.length && match_prefix(path, mount->prefix, &inner)) {
            mount_below = true;
        }
    }
    return mount_below ? (Location){.kind = VFS_DIRECTORY, .info = {.kind = FILE_DIRECTORY}} : location;
}

static Location lookup(const Vfs *vfs, const char *path)
{
    Text relative;
    return project_path(vfs, path, &relative) ? locate(vfs, relative) : (Location){0};
}

bool vfs_writable(const Vfs *vfs, const char *path)
{
    return lookup(vfs, path).kind == VFS_DISK;
}

static int open_archive_file(Archive *archive, Text name, FileStream *result)
{
    ArchiveStream *stream;
    if (archive_stream(archive, name, &stream)) {
        return EIO;
    }
    *result = (FileStream){.archive = stream, .mode = FILE_MODE_READ};
    return 0;
}

int vfs_open(const Vfs *vfs, const char *path, FileMode mode, FileStream *result)
{
    Location location = lookup(vfs, path);
    if (location.kind == VFS_DISK) {
        return file_open(path, mode, result);
    }
    if (mode != FILE_MODE_READ) {
        return EROFS;
    }
    switch (location.kind) {
    case VFS_FILE: return open_archive_file(location.archive, location.name, result);
    case VFS_DIRECTORY: return EISDIR;
    case VFS_BLOCKED: return ENOTDIR;
    default: return ENOENT;
    }
}

int vfs_read_file(const Vfs *vfs, const char *path, size_t limit, FileBytes *result)
{
    FileStream stream;
    int status = vfs_open(vfs, path, FILE_MODE_READ, &stream);
    if (status) return status;
    FileBytes bytes = {0};
    status = file_read(&stream, limit, true, &bytes);
    int close_status = file_close(&stream);
    if (status || close_status) {
        free(bytes.data);
        return status ? status : close_status;
    }
    *result = bytes;
    return 0;
}

int vfs_pin_file(const Vfs *vfs, const char *path, VfsSource *source)
{
    Location location = lookup(vfs, path);
    if (location.kind == VFS_DISK) {
        int status = file_info(path, &location.info);
        if (status) {
            return status;
        }
        location.name = text_from_cstr(path);
    } else if (location.kind != VFS_FILE) {
        return location.kind == VFS_DIRECTORY ? EISDIR : location.kind == VFS_BLOCKED ? ENOTDIR : ENOENT;
    }
    if (location.info.kind != FILE_REGULAR) {
        return location.info.kind == FILE_DIRECTORY ? EISDIR : EINVAL;
    }
    char *name = malloc(location.name.length + 1);
    if (!name) {
        return ENOMEM;
    }
    memcpy(name, location.name.data, location.name.length);
    name[location.name.length] = '\0';
    if (location.archive) {
        archive_retain(location.archive);
    }
    *source = (VfsSource){location.archive, name, location.info};
    return 0;
}

int vfs_open_source(const VfsSource *source, FileStream *result)
{
    return source->archive ? open_archive_file(source->archive, text_from_cstr(source->name), result) :
                             file_open(source->name, FILE_MODE_READ, result);
}

void vfs_release_source(VfsSource *source)
{
    archive_release(source->archive);
    free(source->name);
    *source = (VfsSource){0};
}

int vfs_info(const Vfs *vfs, const char *path, FileInfo *result)
{
    Location location = lookup(vfs, path);
    switch (location.kind) {
    case VFS_DISK: return file_info(path, result);
    case VFS_BLOCKED: return ENOTDIR;
    case VFS_MISSING: return ENOENT;
    default: *result = location.info; return 0;
    }
}

static bool disk_children(const Vfs *vfs, Text relative)
{
    for (size_t i = 0; i < vfs->count; ++i) {
        const VfsMount *mount = &vfs->mounts[i];
        Text inner;
        if (match_prefix(mount->prefix, relative, &inner)) {
            FileInfo info;
            if (!mount->overlay || file_ancestor(mount->archive, inner) ||
                (archive_info(mount->archive, inner, &info) && info.kind == FILE_REGULAR)) {
                return false;
            }
        }
    }
    return true;
}

static Text first_component(Text name)
{
    const char *slash = name.length ? memchr(name.data, '/', name.length) : NULL;
    return slash ? (Text){name.data, (size_t)(slash - name.data)} : name;
}

static bool add_name(FileNames *names, Text name)
{
    char *copy = path_combine("", name);
    if (!copy || !VECTOR_PUSH(names, copy)) {
        free(copy);
        return false;
    }
    return true;
}

static bool mount_children(const VfsMount *mount, Text relative, FileNames *names)
{
    Text inner;
    if (mount->prefix.length > relative.length && match_prefix(relative, mount->prefix, &inner)) {
        return add_name(names, first_component(inner));
    }
    if (!match_prefix(mount->prefix, relative, &inner)) {
        return true;
    }
    Text previous = {0};
    size_t count = archive_count(mount->archive);
    for (size_t i = 0; i < count; ++i) {
        Text child;
        Text entry = archive_name(mount->archive, i);
        if (match_prefix(inner, entry, &child) && child.length) {
            child = first_component(child);
            if (!text_equal(child, previous) && !add_name(names, child)) {
                return false;
            }
            previous = child;
        }
    }
    return true;
}

static int name_compare(const void *left, const void *right)
{
    return strcmp(*(char *const *)left, *(char *const *)right);
}

int vfs_list(const Vfs *vfs, const char *path, FileNames *names)
{
    Text relative;
    if (!project_path(vfs, path, &relative)) {
        return file_list(path, names);
    }
    Location location = locate(vfs, relative);
    if (location.kind == VFS_DISK) {
        return file_list(path, names);
    }
    if (location.kind != VFS_DIRECTORY) {
        return location.kind == VFS_MISSING ? ENOENT : ENOTDIR;
    }
    FileNames candidates = {0};
    if (disk_children(vfs, relative)) {
        int error = file_list(path, &candidates);
        if (error && error != ENOENT && error != ENOTDIR) {
            return error;
        }
    }
    int failure = 0;
    for (size_t i = 0; i < vfs->count; ++i) {
        if (!mount_children(&vfs->mounts[i], relative, &candidates)) {
            failure = ENOMEM;
            break;
        }
    }
    if (!failure && candidates.count > 1) {
        qsort(candidates.data, candidates.count, sizeof *candidates.data, name_compare);
    }
    Text previous = {0};
    for (size_t i = 0; !failure && i < candidates.count; ++i) {
        char *name = candidates.data[i];
        Text part = text_from_cstr(name);
        if (text_equal(part, previous)) {
            continue;
        }
        previous = part;
        char *child = path_combine(path, part);
        if (!child) {
            failure = ENOMEM;
            break;
        }
        FileInfo info;
        int status = vfs_info(vfs, child, &info);
        free(child);
        if (!status) {
            if (!VECTOR_PUSH(names, name)) {
                failure = ENOMEM;
                break;
            }
            candidates.data[i] = NULL;
        } else if (status != ENOENT && status != ENOTDIR) {
            failure = status;
        }
    }
    file_names_destroy(&candidates);
    if (failure) {
        file_names_destroy(names);
    }
    return failure;
}
