#ifndef BLIT_VFS_H
#define BLIT_VFS_H

#include "archive.h"

typedef struct VfsMount VfsMount;

typedef struct {
    char *root;
    VfsMount *mounts;
    size_t count;
    size_t capacity;
    int64_t last_id;
} Vfs;

typedef struct {
    Archive *archive;
    char *name;
    FileInfo info;
} VfsSource;

const char *vfs_init(Vfs *vfs, const char *project_root);
void vfs_destroy(Vfs *vfs);
const char *vfs_mount_base(Vfs *vfs, Archive *archive);
const char *vfs_mount(Vfs *vfs, Archive *archive, Text location, bool overlay, int64_t *id);
bool vfs_unmount(Vfs *vfs, int64_t id);
bool vfs_writable(const Vfs *vfs, const char *path);
int vfs_open(const Vfs *vfs, const char *path, FileMode mode, FileStream *result);
int vfs_read_file(const Vfs *vfs, const char *path, size_t limit, FileBytes *result);
int vfs_info(const Vfs *vfs, const char *path, FileInfo *result);
int vfs_list(const Vfs *vfs, const char *path, FileNames *names);
int vfs_pin_file(const Vfs *vfs, const char *path, VfsSource *source);
int vfs_open_source(const VfsSource *source, FileStream *result);
void vfs_release_source(VfsSource *source);

#endif
