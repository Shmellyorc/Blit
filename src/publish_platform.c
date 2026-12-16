#include "publish_platform.h"
#include "publish_files.h"
#include "semver.h"
#include "binary.h"
#include "image.h"
#include "wire.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

const char *publish_copy_executable(const char *source, const char *destination)
{
    FileStream input = {0};
    StagedFile output = {0};
    int error = file_open(source, FILE_MODE_READ, &input);
    if (!error) {
        error = file_stage(destination, &output);
    }
    if (!error) {
        error = file_transfer(&input, &output.file);
    }
    if (!error) {
        error = file_make_executable(&output.file);
    }
    int closed = file_close(&input);
    if (!error) {
        error = closed ? closed : file_commit_new(&output, destination);
    }
    file_discard(&output);
    return error ? strerror(error) : NULL;
}

const char *publish_icon(const char *root, Text path, int size, FileBytes *png)
{
    char *absolute = file_project_asset_path(root, path);
    if (!absolute) {
        return strerror(errno);
    }
    FileStream input = {0};
    FileBytes bytes = {0};
    int status = file_open(absolute, FILE_MODE_READ, &input);
    free(absolute);
    if (!status) {
        status = file_read(&input, IMAGE_FILE_LIMIT, true, &bytes);
    }
    file_close(&input);
    Image *source = NULL, *resized = NULL;
    const char *error = status ? strerror(status) : image_load(NULL, bytes, &source);
    free(bytes.data);
    if (!error) {
        ImageView view = image_view(source);
        if (view.width != view.height) {
            error = "a platform icon must be a square image";
        } else if (view.width != size) {
            error = image_resize(source, size, size, true, &resized);
        }
    }
    if (!error) {
        error = image_encode(resized ? resized : source, IMAGE_PNG, 100, true, png);
    }
    image_destroy(resized);
    image_destroy(source);
    return error;
}

static const char *write_text(WireOutput *out, const char *path)
{
    const char *error = "cannot encode platform metadata";
    if (!out->failed && out->builder.string) {
        Text text = string_text(out->builder.string);
        int status = file_replace_bytes(path, (const uint8_t *)text.data, text.length);
        error = status ? strerror(status) : NULL;
    }
    string_builder_destroy(&out->builder);
    return error;
}

static void desktop_property(WireOutput *out, const char *key, Text value)
{
    wire_raw(out, key);
    wire_raw(out, "=");
    for (size_t i = 0; i < value.length; ++i) {
        char code = value.data[i];
        switch (code) {
        case '\\': wire_raw(out, "\\\\"); break;
        case '\n': wire_raw(out, "\\n"); break;
        case '\r': wire_raw(out, "\\r"); break;
        case '\t': wire_raw(out, "\\t"); break;
        case ' ': wire_raw(out, "\\s"); break;
        default:
            if ((unsigned char)code < 32 || code == '\x7f') {
                out->failed = true;
            } else {
                wire_append(out, (Text){&code, 1});
            }
            break;
        }
    }
    wire_raw(out, "\n");
}

const char *publish_linux_metadata(const PublishManifest *m, const char *launcher,
                                    const char *desktop, const char *icon, const char *root)
{
    if (m->icon.length) {
        FileBytes png = {0};
        const char *error = publish_icon(root, m->icon, 256, &png);
        if (!error) {
            int status = file_replace_bytes(icon, png.data, png.count);
            error = status ? strerror(status) : NULL;
        }
        free(png.data);
        if (error) {
            return error;
        }
    }
    WireOutput out = {0};
    wire_raw(&out, "[Desktop Entry]\nType=Application\nVersion=1.0\nCategories=Game;\nTerminal=false\n");
    desktop_property(&out, "Name", m->name);
    desktop_property(&out, "Comment", m->description);
    desktop_property(&out, "Exec", text_from_cstr(launcher));
    desktop_property(&out, "X-Blit-Version", m->version);
    if (m->icon.length) {
        desktop_property(&out, "Icon", m->id);
    }
    return write_text(&out, desktop);
}

static void xml_escape(WireOutput *out, Text value)
{
    for (size_t i = 0; i < value.length; ++i) {
        char code = value.data[i];
        if (code == '&') {
            wire_raw(out, "&amp;");
        } else if (code == '<') {
            wire_raw(out, "&lt;");
        } else if (code == '>') {
            wire_raw(out, "&gt;");
        } else if ((unsigned char)code < 32 && code != '\t' && code != '\r' && code != '\n') {
            out->failed = true;
        } else {
            wire_append(out, (Text){&code, 1});
        }
    }
}

static void plist_string(WireOutput *out, const char *key, Text value)
{
    wire_raw(out, "  <key>");
    wire_raw(out, key);
    wire_raw(out, "</key><string>");
    xml_escape(out, value);
    wire_raw(out, "</string>\n");
}

static const char *write_icns(const char *path, const char *root, Text image)
{
    FileBytes png = {0};
    const char *error = publish_icon(root, image, 512, &png);
    size_t length = png.count + 16;
    uint8_t *bytes = error ? NULL : malloc(length);
    if (!error && !bytes) {
        error = "cannot allocate macOS icon";
    }
    if (!error) {
        memcpy(bytes, "icns", 4);
        binary_store_word(bytes + 4, 4, false, length);
        memcpy(bytes + 8, "ic09", 4);
        binary_store_word(bytes + 12, 4, false, png.count + 8);
        memcpy(bytes + 16, png.data, png.count);
        int status = file_replace_bytes(path, bytes, length);
        error = status ? strerror(status) : NULL;
    }
    free(bytes);
    free(png.data);
    return error;
}

const char *publish_macos_metadata(const PublishManifest *m, const char *launcher,
                                    const char *plist, const char *icon, const char *root)
{
    const char *error = m->icon.length ? write_icns(icon, root, m->icon) : NULL;
    if (error) {
        return error;
    }
    Semver version;
    if (!semver_parse(m->version, &version)) {
        return "invalid macOS bundle version";
    }
    char numeric[40];
    snprintf(numeric, sizeof numeric, "%" PRIu32 ".%" PRIu32 ".%" PRIu32, version.major, version.minor, version.patch);
    char category[120];
    if (m->category.length >= sizeof "public.app-category." - 1 &&
        memcmp(m->category.data, "public.app-category.", sizeof "public.app-category." - 1) == 0) {
        snprintf(category, sizeof category, "%.*s", (int)m->category.length, m->category.data);
    } else {
        snprintf(category, sizeof category, "public.app-category.%.*s", (int)m->category.length, m->category.data);
    }
    WireOutput out = {0};
    wire_raw(&out, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                   "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                   "<plist version=\"1.0\"><dict>\n");
    plist_string(&out, "CFBundleName", m->name);
    plist_string(&out, "CFBundleDisplayName", m->name);
    plist_string(&out, "CFBundleIdentifier", m->id);
    plist_string(&out, "CFBundleExecutable", text_from_cstr(launcher));
    plist_string(&out, "CFBundlePackageType", text_from_cstr("APPL"));
    plist_string(&out, "CFBundleVersion", text_from_cstr(numeric));
    plist_string(&out, "CFBundleShortVersionString", text_from_cstr(numeric));
    plist_string(&out, "BlitSemanticVersion", m->version);
    plist_string(&out, "LSApplicationCategoryType", text_from_cstr(category));
    plist_string(&out, "NSHumanReadableCopyright", m->author);
    if (m->icon.length) {
        plist_string(&out, "CFBundleIconFile", text_from_cstr("AppIcon.icns"));
    }
    wire_raw(&out, "</dict></plist>\n");
    return write_text(&out, plist);
}
