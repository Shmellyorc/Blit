#include "archive.h"
#include "binary.h"
#include "paths.h"

#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_mutex.h>
#include <errno.h>
#include <monocypher.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#endif

enum {
    ARCHIVE_VERSION = 1, ARCHIVE_HEADER = 72, ARCHIVE_NONCE_PREFIX = 16, ARCHIVE_TAG = 16,
    ARCHIVE_ENTRY_LIMIT = 16384, ARCHIVE_CHUNK_LIMIT = 1048576, ARCHIVE_CHUNK_SIZE = 65536,
};
#define ARCHIVE_DIRECTORY_LIMIT ((size_t)64 * 1024 * 1024)
#define ARCHIVE_CACHE_BYTES ((size_t)16 * 1024 * 1024)
enum { ARCHIVE_CACHE_SLOTS = 1024 };

static const uint8_t archive_magic[] = {'B', 'L', 'I', 'T', 'P', 'A', 'C', 'K'};

typedef struct {
    uint64_t offset;
    uint32_t raw_size;
    uint32_t stored_size;
    uint32_t checksum;
    CompressionFormat format;
    uint8_t tag[ARCHIVE_TAG];
} ArchiveChunk;

typedef struct {
    uint64_t size;
    char *name;
    size_t first;
    size_t chunks;
} ArchiveEntry;

typedef struct {
    ArchiveChunk *data;
    size_t count;
    size_t capacity;
} Chunks;

typedef struct {
    ArchiveEntry *data;
    size_t count;
    size_t capacity;
} Entries;

typedef enum { ARCHIVE_BUILDING, ARCHIVE_READY, ARCHIVE_FAILED } ArchiveState;

typedef struct {
    uint8_t *data;
    uint32_t checksum;
    uint32_t raw_size;
    uint32_t stored_size;
    CompressionFormat format;
    CompressionFormat stored_format;
    int level;
} CachedChunk;

struct ArchiveCompressionCache {
    CachedChunk entries[ARCHIVE_CACHE_SLOTS];
    size_t bytes;
    size_t count;
};

struct Archive {
    StagedFile staged;
    FileStream backing;
    SDL_Mutex *backing_lock;
    char *path;
    Chunks chunks;
    Entries entries;
    uint64_t backing_start;
    uint64_t backing_length;
    uint64_t data_end;
    uint8_t key[ARCHIVE_KEY_LENGTH];
    uint8_t nonce_prefix[ARCHIVE_NONCE_PREFIX];
    SDL_AtomicInt references;
    ArchiveCompressionCache *cache;
    ArchiveState state;
    CompressionFormat format;
    int level;
    bool encrypted;
};

ArchiveCompressionCache *archive_compression_cache_create(void)
{
    return calloc(1, sizeof(ArchiveCompressionCache));
}

void archive_compression_cache_destroy(ArchiveCompressionCache *cache)
{
    if (cache) {
        for (size_t i = 0; i < ARCHIVE_CACHE_SLOTS; ++i) {
            free(cache->entries[i].data);
        }
        free(cache);
    }
}

void archive_use_compression_cache(Archive *archive, ArchiveCompressionCache *cache)
{
    if (archive->state == ARCHIVE_BUILDING && !archive->encrypted && archive->format != COMPRESSION_STORE) {
        archive->cache = cache;
    }
}

static CachedChunk *find_cached_chunk(Archive *archive, const uint8_t *data, size_t size, uint32_t checksum)
{
    ArchiveCompressionCache *cache = archive->cache;
    if (!cache) {
        return NULL;
    }
    size_t index = checksum % ARCHIVE_CACHE_SLOTS;
    while (cache->entries[index].data) {
        CachedChunk *entry = &cache->entries[index];
        if (entry->checksum == checksum && entry->format == archive->format && entry->level == archive->level &&
            entry->raw_size == size && memcmp(entry->data, data, size) == 0) {
            return entry;
        }
        index = (index + 1) % ARCHIVE_CACHE_SLOTS;
    }
    return &cache->entries[index];
}

static void remember_chunk(Archive *archive, CachedChunk *entry, uint32_t checksum, const uint8_t *data,
                           size_t size, FileBytes stored, CompressionFormat format)
{
    ArchiveCompressionCache *cache = archive->cache;
    size_t bytes = size + stored.count;
    if (cache->count >= ARCHIVE_CACHE_SLOTS / 2 || bytes > ARCHIVE_CACHE_BYTES - cache->bytes) {
        return;
    }
    uint8_t *copy = malloc(bytes);
    if (!copy) {
        return;
    }
    memcpy(copy, data, size);
    if (stored.count) {
        memcpy(copy + size, stored.data, stored.count);
    }
    *entry = (CachedChunk){.data = copy, .checksum = checksum, .raw_size = (uint32_t)size,
                           .stored_size = (uint32_t)stored.count, .format = archive->format,
                           .stored_format = format, .level = archive->level};
    cache->bytes += bytes;
    ++cache->count;
}

struct ArchiveStream {
    Archive *archive;
    const ArchiveEntry *entry;
    uint64_t cursor;
    size_t cached;
    FileBytes buffer;
};

static bool archive_entropy(uint8_t bytes[ARCHIVE_NONCE_PREFIX])
{
#ifdef _WIN32
    return BCryptGenRandom(NULL, bytes, ARCHIVE_NONCE_PREFIX, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    FILE *source = fopen("/dev/urandom", "rb");
    if (!source) {
        return false;
    }
    bool ok = fread(bytes, 1, ARCHIVE_NONCE_PREFIX, source) == ARCHIVE_NONCE_PREFIX;
    fclose(source);
    return ok;
#endif
}

static void archive_nonce(const Archive *archive, uint64_t offset, uint8_t nonce[24])
{
    memcpy(nonce, archive->nonce_prefix, ARCHIVE_NONCE_PREFIX);
    binary_store_word(nonce + ARCHIVE_NONCE_PREFIX, 8, true, offset);
}

static bool ordinary_component(Text component)
{
    return component.length && !text_equal(component, text_from_cstr(".")) &&
           !text_equal(component, text_from_cstr(".."));
}

bool archive_path_valid(Text name)
{
    if (!name.length || name.length > ARCHIVE_NAME_LIMIT) {
        return false;
    }
    size_t start = 0;
    for (size_t i = 0; i < name.length;) {
        unsigned char c = (unsigned char)name.data[i];
        if (c < 0x20 || c == '\\' || c == ':' || c == 0x7f) {
            return false;
        }
        if (c == '/') {
            if (!ordinary_component((Text){name.data + start, i - start})) {
                return false;
            }
            start = i + 1;
        }
        size_t width = utf8_width(name.data + i, name.length - i);
        if (!width) {
            return false;
        }
        i += width;
    }
    return ordinary_component((Text){name.data + start, name.length - start});
}

static char *copy_name(Text name)
{
    return path_combine("", name);
}

static int compare_name(Text first, Text second)
{
    size_t count = first.length < second.length ? first.length : second.length;
    int order = count ? memcmp(first.data, second.data, count) : 0;
    return order ? order : (first.length > second.length) - (first.length < second.length);
}

static int compare_entry(const void *first, const void *second)
{
    return strcmp(((const ArchiveEntry *)first)->name, ((const ArchiveEntry *)second)->name);
}

static size_t lower_entry(const Archive *archive, Text name)
{
    size_t first = 0, last = archive->entries.count;
    while (first < last) {
        size_t mid = first + (last - first) / 2;
        if (compare_name(archive_name(archive, mid), name) < 0) {
            first = mid + 1;
        } else {
            last = mid;
        }
    }
    return first;
}

static const ArchiveEntry *find_entry(const Archive *archive, Text name)
{
    size_t index = lower_entry(archive, name);
    return index < archive->entries.count && text_equal(name, archive_name(archive, index)) ?
           &archive->entries.data[index] : NULL;
}

static const char *archive_io(int error)
{
    return strerror(error);
}

static Archive *new_archive(const char *path, const uint8_t *key)
{
    Archive *archive = calloc(1, sizeof *archive);
    if (!archive) {
        return NULL;
    }
    archive->path = path ? copy_name(text_from_cstr(path)) : NULL;
    archive->backing_lock = SDL_CreateMutex();
    SDL_SetAtomicInt(&archive->references, 1);
    if (!archive->backing_lock || (path && !archive->path)) {
        archive_release(archive);
        return NULL;
    }
    if (key) {
        archive->encrypted = true;
        memcpy(archive->key, key, ARCHIVE_KEY_LENGTH);
    }
    return archive;
}

const char *archive_create(const char *path, CompressionFormat format, int64_t level, bool default_level,
                           const uint8_t *key, Archive **result)
{
    if (format != COMPRESSION_ZSTD && format != COMPRESSION_GZIP && format != COMPRESSION_STORE) {
        return "archive compression must be zstd, gzip or store";
    }
    int resolved;
    const char *failure = compression_level(format, level, default_level, &resolved);
    if (failure) {
        return failure;
    }
    Archive *archive = new_archive(path, key);
    if (!archive) {
        return "out of memory creating archive";
    }
    if (key && !archive_entropy(archive->nonce_prefix)) {
        archive_release(archive);
        return "cannot obtain a random nonce for archive encryption";
    }
    int error = file_stage(path, &archive->staged);
    if (!error) {
        uint8_t header[ARCHIVE_HEADER] = {0};
        error = file_write(&archive->staged.file, header, sizeof header);
    }
    if (error) {
        archive_release(archive);
        return archive_io(error);
    }
    archive->format = format;
    archive->level = resolved;
    archive->data_end = ARCHIVE_HEADER;
    *result = archive;
    return NULL;
}

bool archive_ready(const Archive *archive)
{
    return archive->state == ARCHIVE_READY;
}

const char *archive_destination(const Archive *archive)
{
    return archive->state == ARCHIVE_BUILDING ? archive->path : NULL;
}

void archive_retain(Archive *archive)
{
    SDL_AddAtomicInt(&archive->references, 1);
}

void archive_release(Archive *archive)
{
    if (!archive || SDL_AddAtomicInt(&archive->references, -1) != 1) {
        return;
    }
    file_close(&archive->backing);
    SDL_DestroyMutex(archive->backing_lock);
    file_discard(&archive->staged);
    for (size_t i = 0; i < archive->entries.count; ++i) {
        free(archive->entries.data[i].name);
    }
    crypto_wipe(archive->key, sizeof archive->key);
    free(archive->entries.data);
    free(archive->chunks.data);
    free(archive->path);
    free(archive);
}

size_t archive_count(const Archive *archive)
{
    return archive->entries.count;
}

Text archive_name(const Archive *archive, size_t index)
{
    return text_from_cstr(archive->entries.data[index].name);
}

static const char *prepare_entry(Archive *archive, Text name, ArchiveEntry *result)
{
    if (archive->state != ARCHIVE_BUILDING) {
        return "archive cannot accept entries";
    }
    if (!archive_path_valid(name)) {
        return "archive entry needs a normalized relative path without traversal";
    }
    if (archive->entries.count == ARCHIVE_ENTRY_LIMIT) {
        return "archive entry limit exceeded";
    }
    char *path = copy_name(name);
    if (!path) {
        return "out of memory copying archive entry name";
    }
    for (size_t i = 0; i < archive->entries.count; ++i) {
        const char *existing = archive->entries.data[i].name;
        if (path_contains(existing, path) || path_contains(path, existing)) {
            free(path);
            return "archive entry conflicts with an existing file";
        }
    }
    if (!reserve(&archive->entries.data, &archive->entries.capacity, archive->entries.count + 1,
                 sizeof *archive->entries.data)) {
        free(path);
        return "out of memory recording archive entry";
    }
    *result = (ArchiveEntry){.name = path, .first = archive->chunks.count};
    return NULL;
}

static const char *append_chunk(Archive *archive, const uint8_t *data, size_t size)
{
    if (archive->chunks.count == ARCHIVE_CHUNK_LIMIT) {
        return "archive chunk limit exceeded";
    }
    FileBytes stored = {0};
    CompressionFormat format = archive->format;
    uint32_t checksum = (uint32_t)crc32(0, data, (uInt)size);
    CachedChunk *cached = find_cached_chunk(archive, data, size, checksum);
    const uint8_t *payload = data;
    size_t stored_size = size;
    if (cached && cached->data) {
        format = cached->stored_format;
        if (cached->stored_size) {
            payload = cached->data + size;
            stored_size = cached->stored_size;
        }
    } else if (format != COMPRESSION_STORE) {
        const char *failure = compression_encode(format, data, size, archive->level, false,
                                                  ARCHIVE_CHUNK_SIZE + 1024, &stored);
        if (failure) {
            return failure;
        }
        if (stored.count >= size) {
            free(stored.data);
            stored = (FileBytes){0};
            format = COMPRESSION_STORE;
        } else {
            payload = stored.data;
            stored_size = stored.count;
        }
        if (cached) {
            remember_chunk(archive, cached, checksum, data, size, stored, format);
        }
    }
    ArchiveChunk chunk = {.offset = archive->data_end, .raw_size = (uint32_t)size,
                          .stored_size = (uint32_t)stored_size, .format = format,
                          .checksum = checksum};
    if (!reserve(&archive->chunks.data, &archive->chunks.capacity, archive->chunks.count + 1,
                 sizeof *archive->chunks.data)) {
        free(stored.data);
        return "out of memory recording archive chunk";
    }
    if (archive->encrypted) {
        if (!stored.data) {
            const char *failure = compression_encode(COMPRESSION_STORE, data, size, 0, false, ARCHIVE_CHUNK_SIZE, &stored);
            if (failure) {
                return failure;
            }
        }
        uint8_t nonce[24];
        archive_nonce(archive, chunk.offset, nonce);
        crypto_aead_lock(stored.data, chunk.tag, archive->key, nonce, NULL, 0, stored.data, stored_size);
        payload = stored.data;
    }
    int error = file_write(&archive->staged.file, payload, stored_size);
    free(stored.data);
    if (error) {
        archive->state = ARCHIVE_FAILED;
        return archive_io(error);
    }
    archive->chunks.data[archive->chunks.count++] = chunk;
    archive->data_end += chunk.stored_size;
    return NULL;
}

static const char *finish_entry(Archive *archive, ArchiveEntry entry, const char *failure)
{
    if (failure) {
        if (archive->chunks.count != entry.first) {
            archive->state = ARCHIVE_FAILED;
        }
        free(entry.name);
    } else {
        entry.chunks = archive->chunks.count - entry.first;
        archive->entries.data[archive->entries.count++] = entry;
    }
    return failure;
}

const char *archive_add(Archive *archive, Text name, const uint8_t *bytes, size_t size)
{
    ArchiveEntry entry;
    const char *failure = prepare_entry(archive, name, &entry);
    if (failure) {
        return failure;
    }
    entry.size = size;
    for (size_t i = 0; i < size && !failure;) {
        size_t length = size - i;
        if (length > ARCHIVE_CHUNK_SIZE) {
            length = ARCHIVE_CHUNK_SIZE;
        }
        failure = append_chunk(archive, bytes + i, length);
        i += length;
    }
    return finish_entry(archive, entry, failure);
}

const char *archive_add_stream(Archive *archive, Text name, FileStream *file)
{
    ArchiveEntry entry;
    const char *failure = prepare_entry(archive, name, &entry);
    if (failure) {
        return failure;
    }
    while (!failure) {
        FileBytes chunk;
        int error = file_read(file, ARCHIVE_CHUNK_SIZE, false, &chunk);
        if (error) {
            failure = archive_io(error);
            break;
        }
        size_t length = chunk.count;
        if (length) {
            failure = append_chunk(archive, chunk.data, length);
            entry.size += length;
        }
        free(chunk.data);
        if (length < ARCHIVE_CHUNK_SIZE) {
            break;
        }
    }
    return finish_entry(archive, entry, failure);
}

static bool directory_append(FileBytes *directory, const void *data, size_t count)
{
    if (count > ARCHIVE_DIRECTORY_LIMIT - directory->count ||
        !reserve(&directory->data, &directory->capacity, directory->count + count, 1)) {
        return false;
    }
    memcpy(directory->data + directory->count, data, count);
    directory->count += count;
    return true;
}

static bool directory_word(FileBytes *directory, unsigned width, uint64_t value)
{
    uint8_t bytes[8];
    binary_store_word(bytes, width, true, value);
    return directory_append(directory, bytes, width);
}

static bool write_directory_entry(const Archive *archive, const ArchiveEntry *entry, FileBytes *directory)
{
    size_t name_length = strlen(entry->name);
    if (!directory_word(directory, 4, name_length) || !directory_append(directory, entry->name, name_length) ||
        !directory_word(directory, 8, entry->size) || !directory_word(directory, 4, entry->chunks)) {
        return false;
    }
    for (size_t i = 0; i < entry->chunks; ++i) {
        const ArchiveChunk *chunk = &archive->chunks.data[entry->first + i];
        if (!directory_word(directory, 8, chunk->offset) || !directory_word(directory, 4, chunk->raw_size) ||
            !directory_word(directory, 4, chunk->stored_size) || !directory_word(directory, 4, chunk->checksum) ||
            !directory_word(directory, 1, chunk->format) ||
            (archive->encrypted && !directory_append(directory, chunk->tag, sizeof chunk->tag))) {
            return false;
        }
    }
    return true;
}

static void make_header(const Archive *archive, FileBytes *directory, uint8_t header[ARCHIVE_HEADER])
{
    memcpy(header, archive_magic, sizeof archive_magic);
    binary_store_word(header + 8, 4, true, ARCHIVE_VERSION);
    binary_store_word(header + 12, 4, true, archive->encrypted ? 1 : 0);
    binary_store_word(header + 16, 8, true, archive->data_end);
    binary_store_word(header + 24, 8, true, directory->count);
    binary_store_word(header + 32, 4, true, archive->entries.count);
    if (archive->encrypted) {
        memcpy(header + 40, archive->nonce_prefix, ARCHIVE_NONCE_PREFIX);
        uint8_t nonce[24], empty;
        archive_nonce(archive, 0, nonce);
        uint8_t *data = directory->count ? directory->data : &empty;
        crypto_aead_lock(data, header + 56, archive->key, nonce, header, 56, data, directory->count);
    } else {
        binary_store_word(header + 36, 4, true, crc32(0, directory->data, (uInt)directory->count));
    }
}

static void sort_entries(Archive *archive)
{
    if (archive->entries.count > 1) {
        qsort(archive->entries.data, archive->entries.count, sizeof *archive->entries.data, compare_entry);
    }
}

const char *archive_finish(Archive *archive)
{
    if (archive->state != ARCHIVE_BUILDING) {
        return "archive cannot be finalized";
    }
    FileBytes directory = {0};
    for (size_t i = 0; i < archive->entries.count; ++i) {
        if (!write_directory_entry(archive, &archive->entries.data[i], &directory)) {
            free(directory.data);
            return "archive directory exceeds the size limit or could not be allocated";
        }
    }
    uint8_t header[ARCHIVE_HEADER] = {0};
    make_header(archive, &directory, header);
    int error = file_write(&archive->staged.file, directory.data, directory.count);
    archive->backing_length = archive->data_end + directory.count;
    free(directory.data);
    if (!error) {
        error = file_seek(&archive->staged.file, 0, SEEK_SET);
    }
    if (!error) {
        error = file_write(&archive->staged.file, header, sizeof header);
    }
    if (!error) {
        error = file_commit(&archive->staged, archive->path);
    }
    if (!error) {
        error = file_open(archive->path, FILE_MODE_READ, &archive->backing);
    }
    if (error) {
        archive->state = ARCHIVE_FAILED;
        file_discard(&archive->staged);
        return archive_io(error);
    }
    sort_entries(archive);
    archive->state = ARCHIVE_READY;
    return NULL;
}

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t offset;
} DirectoryReader;

static bool directory_read(DirectoryReader *directory, size_t count, const uint8_t **bytes)
{
    if (count > directory->size - directory->offset) {
        return false;
    }
    *bytes = directory->data + directory->offset;
    directory->offset += count;
    return true;
}

static bool read_directory_word(DirectoryReader *directory, unsigned width, uint64_t *result)
{
    const uint8_t *bytes;
    if (!directory_read(directory, width, &bytes)) {
        return false;
    }
    *result = binary_load_word(bytes, width, true);
    return true;
}

static bool read_directory_chunk(Archive *archive, DirectoryReader *directory, uint64_t *offset,
                                 uint64_t expected_size)
{
    uint64_t position, raw, stored, checksum, format;
    if (!read_directory_word(directory, 8, &position) || !read_directory_word(directory, 4, &raw) ||
        !read_directory_word(directory, 4, &stored) || !read_directory_word(directory, 4, &checksum) ||
        !read_directory_word(directory, 1, &format)) {
        return false;
    }
    if (position != *offset || !stored || stored > raw || raw != expected_size ||
        position > archive->data_end || stored > archive->data_end - position ||
        (format != COMPRESSION_ZSTD && format != COMPRESSION_GZIP && format != COMPRESSION_STORE) ||
        (format == COMPRESSION_STORE && raw != stored)) {
        return false;
    }
    ArchiveChunk chunk = {.offset = position, .raw_size = (uint32_t)raw, .stored_size = (uint32_t)stored,
                          .checksum = (uint32_t)checksum, .format = (CompressionFormat)format};
    if (archive->encrypted) {
        const uint8_t *tag;
        if (!directory_read(directory, ARCHIVE_TAG, &tag)) {
            return false;
        }
        memcpy(chunk.tag, tag, ARCHIVE_TAG);
    }
    *offset += stored;
    archive->chunks.data[archive->chunks.count++] = chunk;
    return true;
}

static const char *read_directory_entry(Archive *archive, DirectoryReader *directory, uint64_t *offset)
{
    uint64_t length, size, chunks;
    const uint8_t *bytes;
    if (!read_directory_word(directory, 4, &length) || length > ARCHIVE_NAME_LIMIT ||
        !directory_read(directory, (size_t)length, &bytes) || !read_directory_word(directory, 8, &size) ||
        !read_directory_word(directory, 4, &chunks)) {
        return "invalid archive directory entry";
    }
    Text name = {(const char *)bytes, (size_t)length};
    if (!archive_path_valid(name)) {
        return "archive contains an invalid or traversing entry path";
    }
    uint64_t expected = size / ARCHIVE_CHUNK_SIZE + (size % ARCHIVE_CHUNK_SIZE != 0);
    size_t width = 21 + (archive->encrypted ? ARCHIVE_TAG : 0);
    if (chunks != expected || chunks > ARCHIVE_CHUNK_LIMIT - archive->chunks.count ||
        chunks > (directory->size - directory->offset) / width) {
        return "invalid archive chunk count";
    }
    size_t first = archive->chunks.count;
    if (!reserve(&archive->chunks.data, &archive->chunks.capacity, first + (size_t)chunks,
                 sizeof *archive->chunks.data)) {
        return "out of memory loading archive directory";
    }
    uint64_t remaining = size;
    for (size_t i = 0; i < (size_t)chunks; ++i) {
        uint64_t part = remaining < ARCHIVE_CHUNK_SIZE ? remaining : ARCHIVE_CHUNK_SIZE;
        if (!read_directory_chunk(archive, directory, offset, part)) {
            return "invalid archive chunk offset, size or compression";
        }
        remaining -= part;
    }
    char *stored = copy_name(name);
    if (!stored) {
        return "out of memory storing archive entry name";
    }
    archive->entries.data[archive->entries.count++] = (ArchiveEntry){size, stored, first, (size_t)chunks};
    return NULL;
}

static const char *directory_names(Archive *archive)
{
    sort_entries(archive);
    for (size_t i = 0; i < archive->entries.count; ++i) {
        Text name = archive_name(archive, i);
        if (i && text_equal(name, archive_name(archive, i - 1))) {
            return "archive contains a duplicate entry path";
        }
        for (size_t j = 0; j < name.length; ++j) {
            if (name.data[j] == '/' && find_entry(archive, (Text){name.data, j})) {
                return "archive entry conflicts with a directory";
            }
        }
    }
    return NULL;
}

// Keep key and authentication diagnostics independent of file-content errors.
static const char missing_key[] = "encrypted archive requires a 32-byte key";
static const char unexpected_key[] = "key supplied for an unencrypted archive";
static const char directory_auth_failed[] = "archive directory authentication failed";

bool archive_key_error(const char *error)
{
    return error == missing_key || error == unexpected_key || error == directory_auth_failed;
}

static const char *decode_directory(Archive *archive, FileBytes *bytes, const uint8_t header[ARCHIVE_HEADER],
                                    size_t count)
{
    if (archive->encrypted) {
        uint8_t nonce[24], empty;
        archive_nonce(archive, 0, nonce);
        uint8_t *data = bytes->count ? bytes->data : &empty;
        if (crypto_aead_unlock(data, header + 56, archive->key, nonce, header, 56, data, bytes->count) != 0) {
            return directory_auth_failed;
        }
    } else if (crc32(0, bytes->data, (uInt)bytes->count) != binary_load_word(header + 36, 4, true)) {
        return "archive directory checksum failed";
    }
    if (!reserve(&archive->entries.data, &archive->entries.capacity, count, sizeof *archive->entries.data)) {
        return "out of memory loading archive directory";
    }
    DirectoryReader directory = {.data = bytes->data, .size = bytes->count};
    uint64_t offset = ARCHIVE_HEADER;
    for (size_t i = 0; i < count; ++i) {
        const char *failure = read_directory_entry(archive, &directory, &offset);
        if (failure) {
            return failure;
        }
    }
    if (directory.offset != directory.size || offset != archive->data_end) {
        return "archive directory does not match file layout";
    }
    return directory_names(archive);
}

static int read_at(Archive *archive, uint64_t offset, size_t count, FileBytes *result)
{
    if (offset > archive->backing_length || count > archive->backing_length - offset) {
        return EINVAL;
    }
    int error = file_seek(&archive->backing, (int64_t)(archive->backing_start + offset), SEEK_SET);
    if (!error) {
        error = file_read(&archive->backing, count, false, result);
    }
    return error;
}

static const char *open_archive(FileStream *source, uint64_t start, uint64_t size, bool entire,
                                const uint8_t *key, Archive **result)
{
    Archive *archive = new_archive(NULL, key);
    if (!archive) {
        file_close(source);
        return "out of memory opening archive";
    }
    archive->backing = *source;
    *source = (FileStream){0};
    int64_t physical_size = 0;
    int error = file_seek(&archive->backing, 0, SEEK_END);
    if (!error) {
        error = file_tell(&archive->backing, &physical_size);
    }
    const char *failure = error ? archive_io(error) : NULL;
    uint64_t length = entire ? (uint64_t)physical_size : size;
    FileBytes header = {0};
    if (!failure && (physical_size < 0 || start > (uint64_t)physical_size ||
                     length > (uint64_t)physical_size - start)) {
        failure = "archive region is outside its backing file";
    }
    if (!failure && length >= ARCHIVE_HEADER) {
        archive->backing_start = start;
        archive->backing_length = length;
        error = read_at(archive, 0, ARCHIVE_HEADER, &header);
        failure = error ? archive_io(error) : NULL;
    }
    if (!failure && (header.count != ARCHIVE_HEADER || memcmp(header.data, archive_magic, sizeof archive_magic))) {
        failure = "invalid archive signature";
    }
    if (!failure) {
        uint64_t version = binary_load_word(header.data + 8, 4, true);
        uint64_t flags = binary_load_word(header.data + 12, 4, true);
        archive->data_end = binary_load_word(header.data + 16, 8, true);
        uint64_t directory_size = binary_load_word(header.data + 24, 8, true);
        uint64_t count = binary_load_word(header.data + 32, 4, true);
        if (version != ARCHIVE_VERSION || flags > 1) {
            failure = "unsupported archive version or flags";
        } else if ((flags == 1) != archive->encrypted) {
            failure = flags ? missing_key : unexpected_key;
        } else if (archive->data_end < ARCHIVE_HEADER || archive->data_end > length ||
                   directory_size != length - archive->data_end || directory_size > ARCHIVE_DIRECTORY_LIMIT ||
                   count > ARCHIVE_ENTRY_LIMIT || count > directory_size / 17) {
            failure = "invalid archive directory offset, size or entry count";
        } else {
            memcpy(archive->nonce_prefix, header.data + 40, ARCHIVE_NONCE_PREFIX);
            FileBytes directory = {0};
            error = read_at(archive, archive->data_end, (size_t)directory_size, &directory);
            failure = error ? archive_io(error) : directory.count != directory_size ? "truncated archive directory" :
                      decode_directory(archive, &directory, header.data, (size_t)count);
            free(directory.data);
        }
    }
    free(header.data);
    if (failure) {
        archive_release(archive);
    } else {
        archive->state = ARCHIVE_READY;
        *result = archive;
    }
    return failure;
}

const char *archive_open(FileStream *source, const uint8_t *key, Archive **result)
{
    return open_archive(source, 0, 0, true, key, result);
}

const char *archive_open_region(FileStream *source, uint64_t start, uint64_t length,
                                const uint8_t *key, Archive **result)
{
    return open_archive(source, start, length, false, key, result);
}

bool archive_info(const Archive *archive, Text name, FileInfo *result)
{
    if (!archive_ready(archive)) {
        return false;
    }
    if (!name.length) {
        *result = (FileInfo){.kind = FILE_DIRECTORY};
        return true;
    }
    if (!archive_path_valid(name)) {
        return false;
    }
    const ArchiveEntry *entry = find_entry(archive, name);
    if (entry) {
        *result = (FileInfo){.kind = FILE_REGULAR, .size = (int64_t)entry->size};
        return true;
    }
    char prefix[ARCHIVE_NAME_LIMIT + 1];
    memcpy(prefix, name.data, name.length);
    prefix[name.length] = '/';
    size_t first = lower_entry(archive, (Text){prefix, name.length + 1});
    if (first < archive->entries.count && strncmp(archive->entries.data[first].name, prefix, name.length + 1) == 0) {
        *result = (FileInfo){.kind = FILE_DIRECTORY};
        return true;
    }
    return false;
}

static const char *stream_chunk(ArchiveStream *stream, size_t index)
{
    if (stream->cached == index) {
        return NULL;
    }
    Archive *archive = stream->archive;
    const ArchiveChunk *chunk = &archive->chunks.data[index];
    FileBytes encoded = {0};
    SDL_LockMutex(archive->backing_lock);
    int error = read_at(archive, chunk->offset, chunk->stored_size, &encoded);
    SDL_UnlockMutex(archive->backing_lock);
    const char *failure = error ? archive_io(error) : NULL;
    if (!failure && encoded.count != chunk->stored_size) {
        failure = "truncated archive chunk";
    }
    if (!failure && archive->encrypted) {
        uint8_t nonce[24];
        archive_nonce(archive, chunk->offset, nonce);
        if (crypto_aead_unlock(encoded.data, chunk->tag, archive->key, nonce, NULL, 0,
                               encoded.data, encoded.count) != 0) {
            failure = "archive chunk authentication failed";
        }
    }
    FileBytes decoded = {0};
    if (!failure) {
        if (chunk->format == COMPRESSION_STORE) {
            decoded = encoded;
            encoded = (FileBytes){0};
        } else {
            failure = compression_decode(chunk->format, encoded.data, encoded.count, chunk->raw_size, &decoded);
        }
    }
    free(encoded.data);
    if (!failure && (decoded.count != chunk->raw_size || crc32(0, decoded.data, (uInt)decoded.count) != chunk->checksum)) {
        failure = "archive chunk checksum or size mismatch";
    }
    if (failure) {
        free(decoded.data);
    } else {
        free(stream->buffer.data);
        stream->buffer = decoded;
        stream->cached = index;
    }
    return failure;
}

static const char read_canceled[] = "archive read canceled";

static const char *read_range(ArchiveStream *stream, uint8_t *buffer, size_t length, SDL_AtomicInt *canceled)
{
    uint64_t offset = stream->cursor;
    size_t written = 0;
    while (written < length) {
        size_t index = stream->entry->first + (size_t)(offset / ARCHIVE_CHUNK_SIZE);
        const char *failure = stream_chunk(stream, index);
        if (failure) {
            return failure;
        }
        size_t within = (size_t)(offset % ARCHIVE_CHUNK_SIZE);
        size_t piece = stream->buffer.count - within;
        if (piece > length - written) {
            piece = length - written;
        }
        memcpy(buffer + written, stream->buffer.data + within, piece);
        written += piece;
        offset += piece;
        // Finish each chunk as a unit. Cancellation during the last
        // chunk must also discard the buffer without advancing the cursor.
        if (canceled && SDL_GetAtomicInt(canceled)) {
            return read_canceled;
        }
    }
    stream->cursor = offset;
    return NULL;
}

static uint64_t stream_available(const ArchiveStream *stream)
{
    return stream->cursor < stream->entry->size ? stream->entry->size - stream->cursor : 0;
}

static const char *stream_range(ArchiveStream *stream, size_t count, bool to_end, SDL_AtomicInt *canceled,
                                FileBytes *result)
{
    uint64_t available = stream_available(stream);
    if (count > FILE_READ_LIMIT || (to_end && available > count)) {
        return "archive read exceeds the 256 MiB buffer limit";
    }
    size_t length = available < count ? (size_t)available : count;
    uint8_t *buffer = length ? malloc(length) : NULL;
    if (length && !buffer) {
        return "out of memory reading archive";
    }
    const char *failure = read_range(stream, buffer, length, canceled);
    if (failure) {
        free(buffer);
        return failure;
    }
    *result = (FileBytes){buffer, length, length};
    return NULL;
}

const char *archive_read(Archive *archive, Text name, uint64_t offset, size_t count, bool to_end, FileBytes *result)
{
    if (!archive_ready(archive)) {
        return "archive must be finalized or opened before reading";
    }
    const ArchiveEntry *entry = find_entry(archive, name);
    if (!entry) {
        return "archive entry does not exist";
    }
    if (offset > entry->size) {
        return "archive read offset is outside the entry";
    }
    ArchiveStream stream = {.archive = archive, .entry = entry, .cursor = offset, .cached = SIZE_MAX};
    const char *failure = stream_range(&stream, count, to_end, NULL, result);
    free(stream.buffer.data);
    return failure;
}

const char *archive_stream(Archive *archive, Text name, ArchiveStream **result)
{
    if (!archive_ready(archive)) {
        return "archive must be finalized or opened before streaming";
    }
    const ArchiveEntry *entry = find_entry(archive, name);
    if (!entry) {
        return "archive entry does not exist";
    }
    ArchiveStream *stream = malloc(sizeof *stream);
    if (!stream) {
        return "out of memory opening archive stream";
    }
    *stream = (ArchiveStream){.archive = archive, .entry = entry, .cached = SIZE_MAX};
    archive_retain(archive);
    *result = stream;
    return NULL;
}

int archive_stream_read(ArchiveStream *stream, size_t count, bool to_end, SDL_AtomicInt *canceled,
                        FileBytes *result)
{
    uint64_t available = stream_available(stream);
    if (count > FILE_READ_LIMIT || (to_end && available > count)) {
        return EFBIG;
    }
    const char *failure = stream_range(stream, count, to_end, canceled, result);
    return failure == read_canceled ? ECANCELED : failure ? EIO : 0;
}

int archive_stream_read_into(ArchiveStream *stream, uint8_t *bytes, size_t count, size_t *read)
{
    *read = 0;
    uint64_t available = stream_available(stream);
    size_t length = available < count ? (size_t)available : count;
    if (read_range(stream, bytes, length, NULL)) {
        return EIO;
    }
    *read = length;
    return 0;
}

int archive_stream_seek(ArchiveStream *stream, int64_t offset, int origin)
{
    uint64_t base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? stream->cursor : stream->entry->size;
    if (offset < 0) {
        uint64_t magnitude = (uint64_t)(-(offset + 1)) + 1;
        if (magnitude > base) {
            return EINVAL;
        }
        stream->cursor = base - magnitude;
    } else {
        if ((uint64_t)offset > (uint64_t)INT64_MAX - base) {
            return EINVAL;
        }
        stream->cursor = base + (uint64_t)offset;
    }
    return 0;
}

int archive_stream_tell(ArchiveStream *stream, int64_t *offset)
{
    *offset = (int64_t)stream->cursor;
    return 0;
}

void archive_stream_close(ArchiveStream *stream)
{
    free(stream->buffer.data);
    archive_release(stream->archive);
    free(stream);
}
