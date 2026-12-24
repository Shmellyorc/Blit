#include "ui_asset.h"
#include "paths.h"
#include "texture_font_asset.h"

#include <errno.h>
#include <monocypher.h>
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
    if (!media->image && !media->image_error) {
        FileBytes bytes = {0};
        int status = vfs_read_file(cache->assets.vfs, media->path, IMAGE_FILE_LIMIT, &bytes);
        media->image_error = status == ENOENT ? "No such file or directory" : status ? "cannot read image resource" :
                             image_load(cache->assets.images, bytes, &media->image);
        free(bytes.data);
    }
    if (!media->image_error) *result = media->image;
    return media->image_error;
}

const char *ui_media_font(UiMediaCache *cache, const char *root, Text name, const Font **result)
{
    UiMedia *media = NULL;
    const char *error = media_entry(cache, root, name, &media);
    if (error) return error;
    if (!media->font && !media->font_error && texture_font_asset_path(name))
        media->font_error = texture_font_asset_load(cache->assets.vfs, cache->assets.images, cache->assets.fonts,
                                                    media->path, root, &media->font);
    if (!media->font && !media->font_error) {
        FileBytes bytes = {0};
        int status = vfs_read_file(cache->assets.vfs, media->path, FONT_FILE_LIMIT, &bytes);
        if (!status) media->font_error = font_load(cache->assets.fonts, bytes, 0, &media->font);
        else {
            free(bytes.data);
            media->font_error = status == ENOENT ? "No such file or directory" : "cannot read font resource";
        }
    }
    if (!media->font_error) *result = media->font;
    return media->font_error;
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

const char *ui_asset_error_image(Image **image)
{
    enum { SIZE = 32 };
    uint8_t rgba[SIZE * SIZE * 4];
    for (int y = 0; y < SIZE; ++y) {
        for (int x = 0; x < SIZE; ++x) {
            bool cross = abs(x - y) <= 1 || abs(x + y - SIZE + 1) <= 1;
            uint8_t *pixel = rgba + (y * SIZE + x) * 4;
            pixel[0] = cross ? 255 : 109;
            pixel[1] = cross ? 154 : 24;
            pixel[2] = cross ? 154 : 36;
            pixel[3] = 255;
        }
    }
    return image_from_pixels(SIZE, SIZE, rgba, sizeof rgba, image);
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

static const char *asset_file(const char *root, Text path, char **result)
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
    free(actual);
    free(directory);
    if (!failure) {
        *result = destination;
        return NULL;
    }
    free(destination);
    return failure;
}

enum { UI_ASSET_DIGEST_SIZE = (UI_ASSET_REVISION_SIZE - 1) / 2 };

static void format_revision(const uint8_t digest[UI_ASSET_DIGEST_SIZE], char revision[UI_ASSET_REVISION_SIZE])
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < UI_ASSET_DIGEST_SIZE; ++i) {
        revision[i * 2] = hex[digest[i] >> 4];
        revision[i * 2 + 1] = hex[digest[i] & 15];
    }
    revision[UI_ASSET_REVISION_SIZE - 1] = '\0';
}

void ui_asset_revision_bytes(const FileBytes *bytes, char revision[UI_ASSET_REVISION_SIZE])
{
    uint8_t digest[UI_ASSET_DIGEST_SIZE];
    crypto_blake2b(digest, sizeof digest, bytes->data, bytes->count);
    format_revision(digest, revision);
}

static const char *asset_revision_file(const char *destination, char revision[UI_ASSET_REVISION_SIZE])
{
    revision[0] = '\0';
    FileStream stream;
    int status = file_open(destination, FILE_MODE_READ, &stream);
    if (status) return status == ENOENT ? NULL : strerror(status);
    uint8_t block[8192], digest[UI_ASSET_DIGEST_SIZE];
    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, sizeof digest);
    size_t total = 0, count = 0;
    do {
        status = file_read_into(&stream, block, sizeof block, &count);
        if (count > FILE_READ_LIMIT - total) status = EFBIG;
        if (!status && count) {
            crypto_blake2b_update(&hash, block, count);
            total += count;
        }
    } while (!status && count == sizeof block);
    int closed = file_close(&stream);
    if (!status) status = closed;
    if (status) return strerror(status);
    crypto_blake2b_final(&hash, digest);
    format_revision(digest, revision);
    return NULL;
}

const char *ui_asset_revision(const char *root, Text path, char revision[UI_ASSET_REVISION_SIZE])
{
    char *destination;
    const char *failure = asset_file(root, path, &destination);
    if (!failure) {
        failure = asset_revision_file(destination, revision);
        free(destination);
    }
    return failure;
}

const char *ui_asset_write_project(const char *root, Text path, const FileBytes *bytes, const Text *expected)
{
    char *destination;
    const char *failure = asset_file(root, path, &destination);
    if (failure) return failure;
    StagedFile staged = {0};
    int status = file_stage(destination, &staged);
    if (!status) status = file_write(&staged.file, bytes->data, bytes->count);
    if (!status && expected && expected->length) {
        char revision[UI_ASSET_REVISION_SIZE];
        failure = asset_revision_file(destination, revision);
        if (!failure && !text_equal(*expected, text_from_cstr(revision)))
            failure = "UI asset changed on disk; save a copy or reopen it";
    }
    if (!status && !failure) {
        bool new_file = expected && !expected->length;
        status = new_file ? file_commit_new(&staged, destination) : file_commit(&staged, destination);
        if (new_file && status == EEXIST) failure = "UI asset already exists; choose another path";
    }
    file_discard(&staged);
    free(destination);
    return failure ? failure : status ? strerror(status) : NULL;
}
