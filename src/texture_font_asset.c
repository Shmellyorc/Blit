#include "texture_font_asset.h"
#include "json.h"
#include "paths.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

bool texture_font_asset_path(Text path)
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

void texture_font_asset_destroy(TextureFontAsset *definition)
{
    free(definition->image);
    free(definition->characters);
    *definition = (TextureFontAsset){0};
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

const char *texture_font_asset_read(const Vfs *vfs, const char *file, TextureFontAsset *definition)
{
    FileBytes bytes = {0};
    const Vfs disk = {0};
    int status = vfs_read_file(vfs ? vfs : &disk, file, 64 * 1024, &bytes);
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
            characters.length > TEXTURE_FONT_ORDER_LIMIT) {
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
    if (failure) texture_font_asset_destroy(definition);
    return failure;
}

const char *texture_font_asset_load(const Vfs *vfs, ImageCache *images, FontStore *fonts,
                                    const char *file, const char *root, Font **result, char **failed_sheet)
{
    *failed_sheet = NULL;
    TextureFontAsset definition = {0};
    const char *failure = texture_font_asset_read(vfs, file, &definition);
    if (!failure && root && !path_contains(root, definition.image))
        failure = "texture font source must stay inside its project";
    FileBytes bytes = {0};
    Image *sheet = NULL;
    if (!failure) {
        int status = vfs_read_file(vfs, definition.image, IMAGE_FILE_LIMIT, &bytes);
        failure = status ? "cannot read texture font source" : image_load(images, bytes, &sheet);
        if (failure) {
            *failed_sheet = definition.image;
            definition.image = NULL;
        }
    }
    if (!failure) failure = font_texture(fonts, sheet,
                    (Text){definition.characters, definition.character_bytes}, definition.options, result);
    free(bytes.data);
    image_destroy(sheet);
    texture_font_asset_destroy(&definition);
    return failure;
}
