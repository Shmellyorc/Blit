#include "game_package.h"
#include "binary.h"
#include "paths.h"
#include "wire.h"

#include <errno.h>
#include <monocypher.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum {
    GAME_FOOTER = 32, GAME_VERSION = 1, GAME_EMBEDDED = 1, GAME_ENCRYPTED = 2, GAME_BUNDLE = 4,
    ARCHIVE_ID_BYTES = 72,
};
static const uint8_t magic[] = {'B', 'L', 'I', 'T', 'G', 'A', 'M', 'E'};

const char *game_package_manifest(Archive *archive, Heap *heap, Value *metadata)
{
    FileInfo info;
    Text name = text_from_cstr(BLIT_GAME_MANIFEST);
    if (!archive_info(archive, name, &info) || info.kind != FILE_REGULAR) {
        return "required archive member is missing";
    }
    if (info.size <= 0 || info.size > 1024 * 1024) {
        return "archive member exceeds size limit or is empty";
    }
    FileBytes bytes = {0};
    const char *error = archive_read(archive, name, 0, (size_t)info.size, false, &bytes);
    if (!error) {
        size_t offset;
        error = json_parse(heap, (Text){(const char *)bytes.data, bytes.count}, 0, (AllocationSite){0},
                           metadata, &offset);
        if (!error && metadata->kind != VALUE_DICT) {
            error = "game metadata must be a JSON object";
        }
    }
    free(bytes.data);
    return error;
}

static int hex_digit(char code)
{
    if (code >= '0' && code <= '9') {
        return code - '0';
    }
    if (code >= 'a' && code <= 'f') {
        return code - 'a' + 10;
    }
    if (code >= 'A' && code <= 'F') {
        return code - 'A' + 10;
    }
    return -1;
}

static const char key_required[] = "set BLIT_PACKAGE_KEY to a 64-digit hexadecimal archive key";

const char *game_package_key(uint8_t key[ARCHIVE_KEY_LENGTH])
{
    const char *hex = getenv("BLIT_PACKAGE_KEY");
    const char *error = key_required;
    if (!hex || strlen(hex) != ARCHIVE_KEY_LENGTH * 2) {
        return error;
    }
    for (size_t i = 0; i < ARCHIVE_KEY_LENGTH; ++i) {
        int high = hex_digit(hex[2 * i]), low = hex_digit(hex[2 * i + 1]);
        if (high < 0 || low < 0) {
            crypto_wipe(key, ARCHIVE_KEY_LENGTH);
            return error;
        }
        key[i] = (uint8_t)(high * 16 + low);
    }
    return NULL;
}

static int length_of(FileStream *file, int64_t *size)
{
    int error = file_seek(file, 0, SEEK_END);
    return error ? error : file_tell(file, size);
}

static int archive_id(FileStream *input, int64_t offset, uint32_t *id)
{
    uint8_t bytes[ARCHIVE_ID_BYTES];
    size_t read = 0;
    int error = file_seek(input, offset, SEEK_SET);
    if (!error) {
        error = file_read_into(input, bytes, sizeof bytes, &read);
    }
    if (!error && read == sizeof bytes) {
        *id = (uint32_t)crc32(0, bytes, sizeof bytes);
        return 0;
    }
    return error ? error : EINVAL;
}

static int make_footer(FileStream *pack, uint32_t flags, uint8_t footer[GAME_FOOTER])
{
    int64_t length = 0;
    uint32_t id = 0;
    int status = length_of(pack, &length);
    if (!status) {
        status = archive_id(pack, 0, &id);
    }
    if (!status) {
        memcpy(footer, magic, sizeof magic);
        binary_store_word(footer + 8, 4, true, GAME_VERSION);
        binary_store_word(footer + 12, 4, true, flags);
        binary_store_word(footer + 16, 8, true, (uint64_t)length);
        binary_store_word(footer + 24, 4, true, id);
        binary_store_word(footer + 28, 4, true, crc32(0, footer, 28));
    }
    return status;
}

static int write_launcher(FileStream *runtime, FileStream *pack, FileStream *output,
                          bool embedded, bool encrypted)
{
    uint8_t footer[GAME_FOOTER];
    uint32_t flags = (embedded ? GAME_EMBEDDED : 0u) | (encrypted ? GAME_ENCRYPTED : 0u);
    int status = make_footer(pack, flags, footer);
    if (!status) {
        status = file_transfer(runtime, output);
    }
    if (!status && embedded) {
        status = file_seek(pack, 0, SEEK_SET);
        if (!status) {
            status = file_transfer(pack, output);
        }
    }
    if (!status) {
        status = file_write(output, footer, sizeof footer);
    }
    return status ? status : file_make_executable(output);
}

const char *game_package_bundle_info(const char *path, const char *descriptor, bool embedded, bool encrypted)
{
    FileStream pack = {0};
    uint8_t footer[GAME_FOOTER];
    uint32_t flags = GAME_BUNDLE | (embedded ? GAME_EMBEDDED : 0u) | (encrypted ? GAME_ENCRYPTED : 0u);
    int status = file_open(path, FILE_MODE_READ, &pack);
    if (!status) {
        status = make_footer(&pack, flags, footer);
    }
    file_close(&pack);
    if (!status) {
        status = file_replace_bytes(descriptor, footer, sizeof footer);
    }
    return status ? strerror(status) : NULL;
}

const char *game_package_launch(const char *player, const char *archive, const char *destination,
                                bool embedded, bool encrypted)
{
    FileStream runtime = {0}, pack = {0};
    StagedFile output = {0};
    int status = file_open(player, FILE_MODE_READ, &runtime);
    if (!status) {
        status = file_open(archive, FILE_MODE_READ, &pack);
    }
    if (!status) {
        status = file_stage(destination, &output);
    }
    if (!status) {
        status = write_launcher(&runtime, &pack, &output.file, embedded, encrypted);
    }
    if (!status) {
        status = file_commit_new(&output, destination);
    }
    file_close(&runtime);
    file_close(&pack);
    file_discard(&output);
    return status ? strerror(status) : NULL;
}

static const char *open_backing(FileStream *input, const char *executable, uint32_t flags,
                                uint64_t length, int64_t executable_length, uint64_t *start, char **sidecar)
{
    *start = 0;
    if (flags & GAME_EMBEDDED) {
        uint64_t footer_at = (uint64_t)(executable_length - GAME_FOOTER);
        if (length >= footer_at) {
            return "embedded archive extends outside its executable";
        }
        *start = footer_at - length;
        return NULL;
    }
    file_close(input);
    size_t size = strlen(executable);
    static const char extension[] = ".blpk";
    char *path = size <= SIZE_MAX - sizeof extension ? malloc(size + sizeof extension) : NULL;
    if (!path) {
        return "cannot allocate sidecar pack path";
    }
    memcpy(path, executable, size);
    memcpy(path + size, extension, sizeof extension);
    *sidecar = path;
    int status = file_open(path, FILE_MODE_READ, input);
    if (status == ENOENT) {
        return "missing game pack alongside the executable (.blpk)";
    }
    int64_t sidecar_length = 0;
    if (!status) {
        status = length_of(input, &sidecar_length);
    }
    return status ? strerror(status) :
           (uint64_t)sidecar_length != length ? "game pack size does not match this executable" : NULL;
}

static bool valid_footer(const uint8_t footer[GAME_FOOTER], uint32_t flags, uint64_t length, bool bundle)
{
    return memcmp(footer, magic, sizeof magic) == 0 &&
           binary_load_word(footer + 28, 4, true) == crc32(0, footer, 28) &&
           binary_load_word(footer + 8, 4, true) == GAME_VERSION && flags <= 7u &&
           bundle == ((flags & GAME_BUNDLE) != 0) && length >= ARCHIVE_ID_BYTES && length <= INT64_MAX;
}

static const char *open_game_archive(FileStream *input, uint64_t start, uint64_t length,
                                     uint32_t flags, uint32_t expected_id, Archive **archive)
{
    uint32_t id;
    if (archive_id(input, (int64_t)start, &id) || id != expected_id) {
        return "game pack header does not match this executable";
    }
    uint8_t key[ARCHIVE_KEY_LENGTH] = {0};
    bool encrypted = (flags & GAME_ENCRYPTED) != 0;
    const char *error = encrypted ? game_package_key(key) : NULL;
    if (!error) {
        error = archive_open_region(input, start, length, encrypted ? key : NULL, archive);
    }
    crypto_wipe(key, sizeof key);
    return error;
}

static const char *read_game(FileStream *input, const char *executable, const uint8_t footer[GAME_FOOTER],
                              int64_t executable_length, Archive **archive, char **root, char **origin)
{
    uint32_t flags = (uint32_t)binary_load_word(footer + 12, 4, true);
    uint64_t length = binary_load_word(footer + 16, 8, true);
    if (!valid_footer(footer, flags, length, false)) {
        return "invalid game package footer";
    }
    uint64_t start;
    const char *error = open_backing(input, executable, flags, length, executable_length, &start, origin);
    if (!error) {
        error = open_game_archive(input, start, length, flags,
                                  (uint32_t)binary_load_word(footer + 24, 4, true), archive);
    }
    if (error) {
        return error;
    }
    *root = path_directory(executable);
    if (!*root) {
        archive_release(*archive);
        *archive = NULL;
        return "cannot resolve game directory";
    }
    return NULL;
}

static const char *open_bundle_pack(const char *bundle, const char *resources, FileStream *descriptor,
                                    Archive **archive, char **origin)
{
    uint8_t footer[GAME_FOOTER];
    int64_t actual;
    int status = length_of(descriptor, &actual);
    size_t read = 0;
    if (!status && actual == GAME_FOOTER) {
        status = file_seek(descriptor, 0, SEEK_SET);
        if (!status) {
            status = file_read_into(descriptor, footer, sizeof footer, &read);
        }
    }
    if (status || read != sizeof footer) {
        return "invalid game bundle descriptor";
    }
    uint32_t flags = (uint32_t)binary_load_word(footer + 12, 4, true);
    uint64_t length = binary_load_word(footer + 16, 8, true);
    if (!valid_footer(footer, flags, length, true)) {
        return "invalid game bundle descriptor";
    }
    char *path;
    if (flags & GAME_EMBEDDED) {
        path = path_combine(resources, text_from_cstr("game.blpk"));
    } else {
        size_t size = strlen(bundle);
        static const char extension[] = ".blpk";
        path = size <= SIZE_MAX - sizeof extension ? malloc(size + sizeof extension) : NULL;
        if (path) {
            memcpy(path, bundle, size);
            memcpy(path + size, extension, sizeof extension);
        }
    }
    if (!path) {
        return "cannot allocate game bundle pack path";
    }
    FileStream backing = {0};
    *origin = path;
    status = file_open(path, FILE_MODE_READ, &backing);
    if (!status) {
        status = length_of(&backing, &actual);
    }
    const char *error;
    if (status == ENOENT) {
        error = flags & GAME_EMBEDDED ? "missing game pack in the app resources (game.blpk)" :
                "missing game pack alongside the app (.app.blpk)";
    } else if (status) {
        error = "cannot open the app's game pack";
    } else if ((uint64_t)actual != length) {
        error = "game pack size does not match the app";
    } else {
        error = open_game_archive(&backing, 0, length, flags,
                                  (uint32_t)binary_load_word(footer + 24, 4, true), archive);
    }
    file_close(&backing);
    return error;
}

static const char *read_bundle(const char *executable, Archive **archive, char **root, char **origin)
{
    char *macos = path_directory(executable);
    char *contents = macos && text_equal(path_basename(macos), text_from_cstr("MacOS")) ? path_directory(macos) : NULL;
    char *bundle = contents && text_equal(path_basename(contents), text_from_cstr("Contents")) ?
                   path_directory(contents) : NULL;
    free(macos);
    size_t length = bundle ? strlen(bundle) : 0;
    char *resources = length > 4 && strcmp(bundle + length - 4, ".app") == 0 ?
                      path_combine(contents, text_from_cstr("Resources")) : NULL;
    char *descriptor = resources ? path_combine(resources, text_from_cstr("BlitGame")) : NULL;
    const char *error = NULL;
    if (descriptor) {
        FileStream input = {0};
        int status = file_open(descriptor, FILE_MODE_READ, &input);
        error = status ? "cannot open BlitGame in the app resources" :
                open_bundle_pack(bundle, resources, &input, archive, origin);
        if (error && !*origin) {
            *origin = descriptor;
            descriptor = NULL;
        }
        file_close(&input);
    }
    if (*archive) {
        *root = path_directory(bundle);
        if (!*root) {
            archive_release(*archive);
            *archive = NULL;
            error = "cannot resolve app location";
        }
    }
    free(descriptor);
    free(resources);
    free(bundle);
    free(contents);
    return error;
}

static bool read_exact(FileStream *file, int64_t offset, uint8_t *bytes, size_t length)
{
    size_t read = 0;
    return offset >= 0 && !file_seek(file, offset, SEEK_SET) &&
           !file_read_into(file, bytes, length, &read) && read == length;
}

static bool footer_before_certificate(FileStream *input, int64_t size, int64_t *launch_size,
                                      uint8_t footer[GAME_FOOTER])
{
    uint8_t dos[64], header[24], optional[152];
    if (!read_exact(input, 0, dos, sizeof dos) || memcmp(dos, "MZ", 2) != 0) {
        return false;
    }
    uint32_t pe = (uint32_t)binary_load_word(dos + 60, 4, true);
    if (pe < sizeof dos || !read_exact(input, pe, header, sizeof header) || memcmp(header, "PE\0\0", 4) != 0 ||
        binary_load_word(header + 20, 2, true) < sizeof optional ||
        !read_exact(input, (int64_t)pe + (int64_t)sizeof header, optional, sizeof optional) ||
        binary_load_word(optional, 2, true) != 0x20b || binary_load_word(optional + 108, 4, true) < 5) {
        return false;
    }
    int64_t certificate = (int64_t)binary_load_word(optional + 144, 4, true);
    uint64_t length = binary_load_word(optional + 148, 4, true);
    if (certificate <= GAME_FOOTER + 7 || certificate % 8 || certificate >= size ||
        length < 8 || length != (uint64_t)(size - certificate)) {
        return false;
    }
    uint8_t tail[GAME_FOOTER + 7];
    if (!read_exact(input, certificate - (int64_t)sizeof tail, tail, sizeof tail)) {
        return false;
    }
    for (size_t padding = 0; padding < 8; ++padding) {
        const uint8_t *candidate = tail + 7 - padding;
        if (memcmp(candidate, magic, sizeof magic) == 0 &&
            binary_load_word(candidate + 28, 4, true) == crc32(0, candidate, 28)) {
            memcpy(footer, candidate, GAME_FOOTER);
            *launch_size = certificate - (int64_t)padding;
            return true;
        }
        if (padding < 7 && tail[sizeof tail - 1 - padding]) {
            break;
        }
    }
    return false;
}

const char *game_package_open(const char *executable, Archive **archive, char **root, char *message, size_t size)
{
    char *origin = NULL;
    FileStream input = {0};
    int status = file_open(executable, FILE_MODE_READ, &input);
    int64_t length = 0;
    if (!status) {
        status = length_of(&input, &length);
    }
    const char *error = NULL;
    if (!status && length >= GAME_FOOTER) {
        uint8_t footer[GAME_FOOTER] = {0};
        size_t read = 0;
        status = file_seek(&input, length - GAME_FOOTER, SEEK_SET);
        if (!status) {
            status = file_read_into(&input, footer, sizeof footer, &read);
        }
        if (!status && read == sizeof footer) {
            int64_t launch_size = length;
            if (memcmp(footer, magic, sizeof magic) == 0 ||
                footer_before_certificate(&input, length, &launch_size, footer)) {
                error = read_game(&input, executable, footer, launch_size, archive, root, &origin);
            }
        }
    }
    file_close(&input);
    if (!status && !error && !*archive) {
        error = read_bundle(executable, archive, root, &origin);
    }
    if (status) {
        error = strerror(status);
    }
    if (error && error != key_required && !archive_key_error(error)) {
        error = path_format_error(message, size, text_from_cstr(origin ? origin : executable), error);
    }
    free(origin);
    return error;
}
