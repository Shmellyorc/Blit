#include "publish_platform.h"
#include "binary.h"
#include "semver.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum {
    PE_SECTION_SIZE = 40, PE_RESOURCE = 2, PE_CERTIFICATE = 4, PE_DIRECTORY = 112,
    RESOURCE_LANGUAGE = 0x0409, RESOURCE_CHARSET = 1200,
};

typedef struct {
    FileBytes bytes;
    bool failed;
} ResourceBuffer;

typedef struct {
    size_t coff, optional, section;
    uint32_t virtual_address, section_alignment, file_alignment;
} PeLayout;

typedef struct {
    uint32_t type;
    const uint8_t *data;
    size_t size;
} Resource;

static uint16_t read16(const uint8_t *bytes, size_t at)
{
    return (uint16_t)binary_load_word(bytes + at, 2, true);
}

static uint32_t read32(const uint8_t *bytes, size_t at)
{
    return (uint32_t)binary_load_word(bytes + at, 4, true);
}

static void put16(uint8_t *bytes, size_t at, uint16_t value)
{
    binary_store_word(bytes + at, 2, true, value);
}

static void put32(uint8_t *bytes, size_t at, uint32_t value)
{
    binary_store_word(bytes + at, 4, true, value);
}

static size_t aligned_size(size_t size, size_t alignment)
{
    return (size + alignment - 1) & ~(alignment - 1);
}

static bool alignment_valid(uint32_t size)
{
    return size && (size & (size - 1u)) == 0;
}

static bool read_layout(FileBytes image, PeLayout *layout)
{
    const uint8_t *data = image.data;
    if (image.count < 64 || memcmp(data, "MZ", 2) != 0) {
        return false;
    }
    uint32_t signature = read32(data, 60);
    if (signature < 64 || signature > image.count - 24 || memcmp(data + signature, "PE\0\0", 4) != 0) {
        return false;
    }
    size_t coff = signature + 4, optional = coff + 20;
    uint16_t optional_size = read16(data, coff + 16), sections = read16(data, coff + 2);
    if (optional_size < PE_DIRECTORY + 8 * (PE_CERTIFICATE + 1) ||
        optional_size > image.count - optional || !sections || sections >= 96 ||
        read16(data, optional) != 0x20b || read32(data, optional + 108) <= PE_CERTIFICATE ||
        read32(data, optional + PE_DIRECTORY + PE_RESOURCE * 8) ||
        read32(data, optional + PE_DIRECTORY + PE_CERTIFICATE * 8)) {
        return false;
    }
    uint32_t headers = read32(data, optional + 60);
    size_t first_section = optional + optional_size;
    size_t next_section = first_section + sections * PE_SECTION_SIZE;
    if (headers > image.count || next_section > headers || headers - next_section < PE_SECTION_SIZE) {
        return false;
    }
    uint32_t section_alignment = read32(data, optional + 32), file_alignment = read32(data, optional + 36);
    uint32_t virtual_address = read32(data, optional + 56);
    if (!alignment_valid(section_alignment) || !alignment_valid(file_alignment) ||
        file_alignment < 512 || file_alignment > 65536 || section_alignment < file_alignment ||
        !virtual_address || virtual_address % section_alignment) {
        return false;
    }
    for (size_t i = 0; i < sections; ++i) {
        size_t at = first_section + i * PE_SECTION_SIZE;
        uint32_t raw = read32(data, at + 20), raw_size = read32(data, at + 16);
        uint32_t virt = read32(data, at + 12), virt_size = read32(data, at + 8);
        if ((raw_size && (raw < headers || raw > image.count || raw_size > image.count - raw)) ||
            virt >= virtual_address || virt_size > virtual_address - virt) {
            return false;
        }
    }
    *layout = (PeLayout){coff, optional, next_section, virtual_address, section_alignment, file_alignment};
    return true;
}

static void append(ResourceBuffer *buffer, const void *data, size_t size)
{
    FileBytes *bytes = &buffer->bytes;
    if (buffer->failed || size > UINT16_MAX - bytes->count ||
        !reserve(&bytes->data, &bytes->capacity, bytes->count + size, 1)) {
        buffer->failed = true;
        return;
    }
    if (size) {
        memcpy(bytes->data + bytes->count, data, size);
    }
    bytes->count += size;
}

static void word(ResourceBuffer *buffer, uint16_t value)
{
    uint8_t bytes[2];
    put16(bytes, 0, value);
    append(buffer, bytes, sizeof bytes);
}

static void padding(ResourceBuffer *buffer)
{
    const uint8_t zeros[3] = {0};
    size_t pad = aligned_size(buffer->bytes.count, 4) - buffer->bytes.count;
    append(buffer, zeros, pad);
}

static void wide_text(ResourceBuffer *buffer, Text text)
{
    for (size_t i = 0; i < text.length; ) {
        const char *at = text.data + i;
        size_t width = utf8_width(at, text.length - i);
        if (!width) {
            buffer->failed = true;
            return;
        }
        static const uint32_t masks[] = {0, 0x7f, 0x1f, 0x0f, 0x07};
        uint32_t code = (uint8_t)at[0] & masks[width];
        for (size_t k = 1; k < width; ++k) {
            code = (code << 6) | ((uint8_t)at[k] & 0x3fu);
        }
        if (code < 0x10000u) {
            word(buffer, (uint16_t)code);
        } else {
            uint32_t pair = code - 0x10000u;
            word(buffer, (uint16_t)(0xd800u | (pair >> 10)));
            word(buffer, (uint16_t)(0xdc00u | (pair & 0x3ffu)));
        }
        i += width;
    }
    word(buffer, 0);
}

static size_t block_start(ResourceBuffer *buffer, const char *key, uint16_t length, bool text)
{
    padding(buffer);
    size_t at = buffer->bytes.count;
    word(buffer, 0);
    word(buffer, length);
    word(buffer, text ? 1 : 0);
    wide_text(buffer, text_from_cstr(key));
    padding(buffer);
    return at;
}

static void block_end(ResourceBuffer *buffer, size_t at)
{
    if (!buffer->failed) {
        put16(buffer->bytes.data, at, (uint16_t)(buffer->bytes.count - at));
    }
}

static void version_text(ResourceBuffer *buffer, const char *key, Text value)
{
    size_t block = block_start(buffer, key, 0, true), start = buffer->bytes.count;
    wide_text(buffer, value);
    if (!buffer->failed) {
        put16(buffer->bytes.data, block + 2, (uint16_t)((buffer->bytes.count - start) / 2));
    }
    block_end(buffer, block);
}

static bool version_resource(ResourceBuffer *buffer, const PublishManifest *manifest, const char *name)
{
    Semver version;
    if (!semver_parse(manifest->version, &version) ||
        version.major > UINT16_MAX || version.minor > UINT16_MAX || version.patch > UINT16_MAX) {
        return false;
    }
    uint32_t high = version.major << 16 | version.minor, low = version.patch << 16;
    uint32_t fields[] = {0xfeef04bdu, 0x10000u, high, low, high, low, 0x3fu,
                         version.prerelease.length ? 2u : 0u, 0x40004u, 1, 0, 0, 0};
    uint8_t fixed[sizeof fields];
    for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i) {
        put32(fixed, 4 * i, fields[i]);
    }
    size_t root = block_start(buffer, "VS_VERSION_INFO", sizeof fixed, false);
    append(buffer, fixed, sizeof fixed);
    size_t strings = block_start(buffer, "StringFileInfo", 0, true);
    size_t table = block_start(buffer, "040904B0", 0, true);
    version_text(buffer, "CompanyName", manifest->author);
    version_text(buffer, "FileDescription", manifest->description.length ? manifest->description : manifest->name);
    version_text(buffer, "ProductName", manifest->name);
    version_text(buffer, "ProductVersion", manifest->version);
    version_text(buffer, "FileVersion", manifest->version);
    version_text(buffer, "InternalName", manifest->id);
    version_text(buffer, "OriginalFilename", text_from_cstr(name));
    block_end(buffer, table);
    block_end(buffer, strings);
    size_t vars = block_start(buffer, "VarFileInfo", 0, true);
    size_t translation = block_start(buffer, "Translation", 4, false);
    word(buffer, RESOURCE_LANGUAGE);
    word(buffer, RESOURCE_CHARSET);
    block_end(buffer, translation);
    block_end(buffer, vars);
    block_end(buffer, root);
    return !buffer->failed;
}

static FileBytes resource_table(const Resource *items, size_t count, uint32_t address)
{
    const size_t tree = 16 + 8 * count;
    size_t bytes = tree + 64 * count;
    for (size_t i = 0; i < count; ++i) {
        bytes += aligned_size(items[i].size, 4);
    }
    if (bytes > UINT32_MAX - address) {
        return (FileBytes){0};
    }
    uint8_t *data = calloc(1, bytes);
    if (!data) {
        return (FileBytes){0};
    }
    put16(data, 14, (uint16_t)count);
    size_t payload = tree + 64 * count;
    for (size_t i = 0; i < count; ++i) {
        uint32_t type = (uint32_t)(tree + 64 * i), name = type + 24u, entry = name + 24u;
        put32(data, 16 + 8 * i, items[i].type);
        put32(data, 20 + 8 * i, 0x80000000u | type);
        put16(data, type + 14u, 1);
        put32(data, type + 16u, 1);
        put32(data, type + 20u, 0x80000000u | name);
        put16(data, name + 14u, 1);
        put32(data, name + 16u, RESOURCE_LANGUAGE);
        put32(data, name + 20u, entry);
        put32(data, entry, address + (uint32_t)payload);
        put32(data, entry + 4u, (uint32_t)items[i].size);
        memcpy(data + payload, items[i].data, items[i].size);
        payload += aligned_size(items[i].size, 4);
    }
    return (FileBytes){data, bytes, bytes};
}

static bool store_resources(FileBytes *image, PeLayout pe, FileBytes resources)
{
    size_t raw = aligned_size(image->count, pe.file_alignment);
    size_t stored = aligned_size(resources.count, pe.file_alignment);
    size_t memory = aligned_size(resources.count, pe.section_alignment);
    uint32_t previous = read32(image->data, pe.optional + 8);
    if (raw > UINT32_MAX || stored > UINT32_MAX - raw || memory > UINT32_MAX - pe.virtual_address ||
        stored > UINT32_MAX - previous || !reserve(&image->data, &image->capacity, raw + stored, 1)) {
        return false;
    }
    uint8_t *data = image->data;
    memset(data + image->count, 0, raw + stored - image->count);
    memcpy(data + raw, resources.data, resources.count);
    uint16_t count = read16(data, pe.coff + 2);
    put16(data, pe.coff + 2, (uint16_t)(count + 1));
    put32(data, pe.optional + 8, previous + (uint32_t)stored);
    put32(data, pe.optional + 56, pe.virtual_address + (uint32_t)memory);
    put32(data, pe.optional + 64, 0);
    put32(data, pe.optional + PE_DIRECTORY + PE_RESOURCE * 8, pe.virtual_address);
    put32(data, pe.optional + PE_DIRECTORY + PE_RESOURCE * 8 + 4, (uint32_t)resources.count);
    uint8_t *section = data + pe.section;
    memset(section, 0, PE_SECTION_SIZE);
    memcpy(section, ".rsrc", 5);
    put32(section, 8, (uint32_t)resources.count);
    put32(section, 12, pe.virtual_address);
    put32(section, 16, (uint32_t)stored);
    put32(section, 20, (uint32_t)raw);
    put32(section, 36, 0x40000040u);
    image->count = raw + stored;
    return true;
}

static const uint8_t app_manifest[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
    "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">"
    "<trustInfo xmlns=\"urn:schemas-microsoft-com:asm.v3\"><security><requestedPrivileges>"
    "<requestedExecutionLevel level=\"asInvoker\" uiAccess=\"false\"/>"
    "</requestedPrivileges></security></trustInfo>"
    "<application xmlns=\"urn:schemas-microsoft-com:asm.v3\"><windowsSettings>"
    "<dpiAwareness xmlns=\"http://schemas.microsoft.com/SMI/2016/WindowsSettings\">PerMonitorV2</dpiAwareness>"
    "<longPathAware xmlns=\"http://schemas.microsoft.com/SMI/2016/WindowsSettings\">true</longPathAware>"
    "</windowsSettings></application></assembly>";

const char *publish_windows_resources(const PublishManifest *manifest, const char *source, const char *output,
                                       const char *launcher, const char *project)
{
    FileStream input = {0};
    FileBytes image = {0}, png = {0}, table = {0};
    ResourceBuffer version = {0};
    int status = file_open(source, FILE_MODE_READ, &input);
    if (!status) {
        status = file_read(&input, FILE_READ_LIMIT, true, &image);
    }
    file_close(&input);
    PeLayout pe = {0};
    const char *error = status ? strerror(status) :
                        !read_layout(image, &pe) ? "player lacks space for unsigned PE resources" : NULL;
    if (!error && !version_resource(&version, manifest, launcher)) {
        error = "cannot encode Windows version information; numeric components must fit 16 bits";
    }
    if (!error && manifest->icon.length) {
        error = publish_icon(project, manifest->icon, 256, &png);
    }
    if (!error) {
        uint8_t icon_group[20] = {0};
        put16(icon_group, 2, 1);
        put16(icon_group, 4, 1);
        put16(icon_group, 10, 1);
        put16(icon_group, 12, 32);
        put32(icon_group, 14, (uint32_t)png.count);
        put16(icon_group, 18, 1);
        Resource entries[] = {{3, png.data, png.count}, {14, icon_group, sizeof icon_group},
                              {16, version.bytes.data, version.bytes.count},
                              {24, app_manifest, sizeof app_manifest - 1}};
        size_t first = png.count ? 0u : 2u;
        table = resource_table(entries + first, sizeof entries / sizeof *entries - first, pe.virtual_address);
        if (!table.data || !store_resources(&image, pe, table)) {
            error = "cannot add resources to the Windows executable";
        }
    }
    if (!error) {
        status = file_replace_bytes(output, image.data, image.count);
        error = status ? strerror(status) : NULL;
    }
    free(table.data);
    free(version.bytes.data);
    free(png.data);
    free(image.data);
    return error;
}
