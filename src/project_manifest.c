#include "project_manifest.h"
#include "file_system.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

bool project_manifest_canonical(const char *path)
{
    return text_equal(path_basename(path), text_from_cstr(BLIT_PROJECT_FILE));
}

int project_manifest_at(const char *directory, const char *name, char **path)
{
    *path = path_combine(directory, text_from_cstr(name));
    if (!*path) return ENOMEM;
    FileInfo info;
    int status = file_info_nofollow(*path, &info);
    if (status == ENOENT) {
        free(*path);
        *path = NULL;
    }
    return status ? status : info.kind == FILE_REGULAR ? 0 : EINVAL;
}

int project_manifest_find(const char *directory, char **path)
{
    int status = project_manifest_at(directory, BLIT_PROJECT_FILE, path);
    char *parent = NULL;
    while (status == ENOENT && strlen(directory) > path_root_length(directory)) {
        char *next = path_directory(directory);
        if (!next) { status = ENOMEM; break; }
        if (strlen(next) >= strlen(directory)) { free(next); break; }
        free(parent);
        directory = parent = next;
        status = project_manifest_at(directory, BLIT_PROJECT_FILE, path);
    }
    free(parent);
    return status;
}
