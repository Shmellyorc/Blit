#include "ui_asset.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const char *media_entry(UiMediaCache *cache, const char *root, Text name, UiMedia **result)
{
    char *path = NULL;
    const char *failure = path_project(root, name, &path);
    if (failure) return failure;
    HeapStatus status = HEAP_OK;
    if (cache->paths.kind != VALUE_DICT)
        status = heap_make_dict(&cache->index, TYPE_ANY, TYPE_ANY, false, 0, (AllocationSite){0}, &cache->paths);
    Value index = {0}, key = value_string(text_from_cstr(path));
    if (!status) status = heap_dict_get(&cache->index, cache->paths, key, &index);
    int64_t position = 0;
    if (!status && !value_as_integer(index, &position)) {
        position = (int64_t)cache->entries.count;
        if (VECTOR_PUSH(&cache->entries, ((UiMedia){.path = path}))) {
            status = heap_dict_set(&cache->index, cache->paths, key, value_integer(position), TYPE_INT);
            path = NULL;
        } else status = HEAP_NO_MEMORY;
    }
    free(path);
    if (status) return heap_status_message(status);
    *result = &cache->entries.data[position];
    return NULL;
}

const char *ui_media_image(UiMediaCache *cache, const char *root, Text name, const Image **result)
{
    UiMedia *media = NULL;
    const char *error = media_entry(cache, root, name, &media);
    if (error) return error;
    if (!media->image) {
        FileBytes bytes = {0};
        int status = vfs_read_file(cache->assets.vfs, media->path, IMAGE_FILE_LIMIT, &bytes);
        error = status ? strerror(status) : image_load(cache->assets.images, bytes, &media->image);
        free(bytes.data);
    }
    if (!error) *result = media->image;
    return error;
}

const char *ui_media_font(UiMediaCache *cache, const char *root, Text name, const Font **result)
{
    UiMedia *media = NULL;
    const char *error = media_entry(cache, root, name, &media);
    if (error) return error;
    if (!media->font) {
        FileBytes bytes = {0};
        int status = vfs_read_file(cache->assets.vfs, media->path, FONT_FILE_LIMIT, &bytes);
        if (!status) error = font_load(cache->assets.fonts, bytes, 0, &media->font);
        else {
            free(bytes.data);
            error = strerror(status);
        }
    }
    if (!error) *result = media->font;
    return error;
}

void ui_media_destroy(UiMediaCache *cache)
{
    heap_destroy(&cache->index);
    for (size_t i = 0; i < cache->entries.count; ++i) {
        UiMedia *media = &cache->entries.data[i];
        free(media->path);
        image_destroy(media->image);
        font_destroy(media->font);
    }
    free(cache->entries.data);
}

const char *ui_asset_read_definition(const Vfs *vfs, const char *root, Text name, size_t limit,
                                     FileBytes *bytes, char **asset_root)
{
    char *path;
    const char *failure = path_project(root, name, &path);
    if (failure) return failure;
    VfsSource source = {0};
    FileStream stream;
    int status = vfs_pin_file(vfs, path, &source);
    if (!status) status = vfs_open_source(&source, &stream);
    if (!status) {
        status = file_read(&stream, limit, true, bytes);
        int closed = file_close(&stream);
        if (!status) status = closed;
    }
    failure = status ? strerror(status) : NULL;
    if (!failure && source.archive) {
        /* Resolve resources in the same virtual project where this member was mounted. */
        size_t length = strlen(path), member = strlen(source.name);
        if (length <= member || path[length - member - 1] != '/' || strcmp(path + length - member, source.name) != 0) {
            failure = "UI definition path does not match its mounted asset";
        } else {
            size_t prefix = length - member - 1, volume = path_root_length(path);
            path[prefix > volume ? prefix : volume] = '\0';
            *asset_root = path;
            path = NULL;
        }
    }
    vfs_release_source(&source);
    free(path);
    return failure;
}

int ui_asset_read_local(const char *file, size_t limit, FileBytes *bytes)
{
    FileStream input;
    int status = file_open(file, FILE_MODE_READ, &input);
    if (!status) {
        status = file_read(&input, limit, true, bytes);
        int closed = file_close(&input);
        if (!status) status = closed;
    }
    return status;
}

const char *ui_asset_write_project(const char *root, Text path, const FileBytes *bytes)
{
    if (!archive_path_valid(path)) return "expected a project-relative UI asset path";
    char *destination = path_combine(root, path);
    if (!destination) return "out of memory resolving UI asset destination";
    char *directory = path_directory(destination);
    char *actual = directory ? path_real(directory, true) : NULL;
    const char *failure = NULL;
    if (!actual || strcmp(actual, directory) != 0) failure = "UI asset destination must be in a regular project directory";
    if (!failure) {
        FileInfo info;
        int status = file_info_nofollow(destination, &info);
        if (status != ENOENT && (status || info.kind != FILE_REGULAR))
            failure = "UI asset destination must be a regular file";
    }
    if (!failure) {
        int status = file_replace_bytes(destination, bytes->data, bytes->count);
        if (status) failure = strerror(status);
    }
    free(actual);
    free(directory);
    free(destination);
    return failure;
}
