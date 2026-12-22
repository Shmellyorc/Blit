#include "ui_asset.h"
#include "paths.h"
#include "json.h"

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

bool ui_texture_font_path(Text path)
{
    const char suffix[] = ".texturefont";
    size_t length = sizeof suffix - 1;
    if (path.length < length) return false;
    for (size_t i = 0; i < length; ++i) {
        char ch = path.data[path.length - length + i];
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (ch != suffix[i]) return false;
    }
    return true;
}

void ui_texture_font_destroy(UiTextureFont *definition)
{
    free(definition->image);
    free(definition->characters);
    *definition = (UiTextureFont){0};
}

static bool texture_font_field(Heap *heap, Value record, const char *name, Value *value)
{
    return heap_dict_get(heap, record, value_string(text_from_cstr(name)), value) == HEAP_OK;
}

static bool texture_font_number(Heap *heap, Value record, const char *name, double *number)
{
    Value value = {0}, converted;
    if (!texture_font_field(heap, record, name, &value)) return false;
    if (value.kind == VALUE_NIL) return true;
    if (value_coerce(value, TYPE_FLOAT, &converted)) return false;
    *number = converted.as.decimal;
    return font_texture_spacing_valid(*number);
}

const char *ui_texture_font_read(const Vfs *vfs, const char *file, UiTextureFont *definition)
{
    FileBytes bytes = {0};
    int status = vfs ? vfs_read_file(vfs, file, 64 * 1024, &bytes) :
                       ui_asset_read_local(file, 64 * 1024, &bytes);
    if (status) {
        free(bytes.data);
        return status == ENOENT ? "No such file or directory" : "cannot read texture font resource";
    }
    Heap heap = {0};
    Value record = {0}, source = {0}, order = {0}, version = {0};
    size_t position = 0;
    const char *failure = json_parse(&heap, (Text){(const char *)bytes.data, bytes.count},
                                     0, (AllocationSite){0}, &record, &position);
    TextureFontOptions options = {.spacing = 1, .line_spacing = 2};
    if (!failure && (record.kind != VALUE_DICT ||
        !texture_font_field(&heap, record, "source", &source) || value_type(source) != TYPE_STRING ||
        !texture_font_field(&heap, record, "characters", &order) || value_type(order) != TYPE_STRING ||
        !texture_font_number(&heap, record, "spacing", &options.spacing) ||
        !texture_font_number(&heap, record, "line_spacing", &options.line_spacing)))
        failure = "invalid texture font definition";
    if (!failure && texture_font_field(&heap, record, "version", &version) && version.kind != VALUE_NIL) {
        int64_t number;
        if (!value_as_integer(version, &number) || number != 1)
            failure = "unsupported texture font definition version";
    }
    if (!failure) {
        Text path = value_string_text(source), characters = value_string_text(order);
        char *directory = path_directory(file);
        if (!directory || !path.length || memchr(path.data, '\0', path.length) || !characters.length ||
            characters.length > 4096) {
            failure = "texture font requires a PNG source and a glyph order";
        } else {
            char *relative = NULL;
            failure = path_normalize(path, &relative);
            if (!failure && path_root_length(relative)) failure = "texture font source must be relative";
            if (!failure) {
                Text ext = path_extension(relative);
                if (ext.length != 3 || (ext.data[0] != 'p' && ext.data[0] != 'P') ||
                    (ext.data[1] != 'n' && ext.data[1] != 'N') ||
                    (ext.data[2] != 'g' && ext.data[2] != 'G'))
                    failure = "texture font requires a PNG source";
            }
            if (!failure) failure = path_project(directory, text_from_cstr(relative), &definition->image);
            free(relative);
            if (!failure) {
                definition->characters = malloc(characters.length);
                if (!definition->characters) failure = "out of memory reading texture font";
                else {
                    memcpy(definition->characters, characters.data, characters.length);
                    definition->character_bytes = characters.length;
                    definition->options = options;
                }
            }
        }
        free(directory);
    }
    heap_destroy(&heap);
    free(bytes.data);
    if (failure) ui_texture_font_destroy(definition);
    return failure;
}

const char *ui_texture_font_load(UiAssets assets, const char *file, const char *root, Font **result)
{
    UiTextureFont definition = {0};
    const char *failure = ui_texture_font_read(assets.vfs, file, &definition);
    if (!failure && root && !path_contains(root, definition.image))
        failure = "texture font source must stay inside its project";
    FileBytes bytes = {0};
    Image *sheet = NULL;
    if (!failure) {
        int status = vfs_read_file(assets.vfs, definition.image, IMAGE_FILE_LIMIT, &bytes);
        failure = status ? "cannot read texture font source" : image_load(assets.images, bytes, &sheet);
    }
    if (!failure) failure = font_texture(assets.fonts, sheet,
                    (Text){definition.characters, definition.character_bytes}, definition.options, result);
    free(bytes.data);
    image_destroy(sheet);
    ui_texture_font_destroy(&definition);
    return failure;
}

const char *ui_media_font(UiMediaCache *cache, const char *root, Text name, const Font **result)
{
    UiMedia *media = NULL;
    const char *error = media_entry(cache, root, name, &media);
    if (error) return error;
    if (!media->font && !media->font_error && ui_texture_font_path(name))
        media->font_error = ui_texture_font_load(cache->assets, media->path, root, &media->font);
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
