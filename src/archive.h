#ifndef BLIT_ARCHIVE_H
#define BLIT_ARCHIVE_H

#include "compression.h"

typedef struct Archive Archive;
typedef struct ArchiveCompressionCache ArchiveCompressionCache;

#define ARCHIVE_KEY_LENGTH 32
#define ARCHIVE_NAME_LIMIT 4096

bool archive_path_valid(Text name);
const char *archive_create(const char *path, CompressionFormat format, int64_t level, bool default_level,
                           const uint8_t *key, Archive **result);
ArchiveCompressionCache *archive_compression_cache_create(void);
void archive_compression_cache_destroy(ArchiveCompressionCache *cache);
void archive_use_compression_cache(Archive *archive, ArchiveCompressionCache *cache);
bool archive_key_error(const char *error);
const char *archive_open(FileStream *source, const uint8_t *key, Archive **result);
const char *archive_open_region(FileStream *source, uint64_t start, uint64_t length,
                                const uint8_t *key, Archive **result);
const char *archive_add(Archive *archive, Text name, const uint8_t *bytes, size_t size);
const char *archive_add_stream(Archive *archive, Text name, FileStream *file);
const char *archive_finish(Archive *archive);
bool archive_ready(const Archive *archive);
const char *archive_destination(const Archive *archive);
void archive_retain(Archive *archive);
void archive_release(Archive *archive);
size_t archive_count(const Archive *archive);
Text archive_name(const Archive *archive, size_t index);
bool archive_info(const Archive *archive, Text name, FileInfo *result);
const char *archive_read(Archive *archive, Text name, uint64_t offset, size_t size, bool to_end, FileBytes *result);
const char *archive_stream(Archive *archive, Text name, ArchiveStream **result);
int archive_stream_read(ArchiveStream *stream, size_t count, bool to_end, struct SDL_AtomicInt *canceled,
                        FileBytes *result);
int archive_stream_read_into(ArchiveStream *stream, uint8_t *bytes, size_t count, size_t *read);
int archive_stream_seek(ArchiveStream *stream, int64_t offset, int origin);
int archive_stream_tell(ArchiveStream *stream, int64_t *offset);
void archive_stream_close(ArchiveStream *stream);

#endif
