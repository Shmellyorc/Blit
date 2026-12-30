#ifndef BLIT_FILE_SYSTEM_H
#define BLIT_FILE_SYSTEM_H

#include "source.h"

typedef enum {
    FILE_MODE_READ, FILE_MODE_WRITE, FILE_MODE_APPEND,
    FILE_MODE_READ_WRITE, FILE_MODE_WRITE_READ, FILE_MODE_APPEND_READ,
    FILE_MODE_COUNT,
} FileMode;

typedef enum { FILE_IDLE, FILE_READING, FILE_WRITING } FileDirection;
typedef enum { FILE_ORIGIN_START, FILE_ORIGIN_CURRENT, FILE_ORIGIN_END, FILE_ORIGIN_COUNT } FileOrigin;
typedef enum { FILE_REGULAR, FILE_DIRECTORY, FILE_OTHER, FILE_KIND_COUNT } FileKind;
typedef struct ArchiveStream ArchiveStream;
struct SDL_AtomicInt;

typedef struct {
    FILE *stream;
    ArchiveStream *archive;
    FileMode mode;
    FileDirection direction;
} FileStream;

typedef struct {
    FileStream file;
    char *name;
    struct FileAccess *access;
} StagedFile;

typedef struct {
    uint8_t *data;
    size_t count;
    size_t capacity;
} FileBytes;

typedef struct {
    char **data;
    size_t count;
    size_t capacity;
} FileNames;

typedef struct {
    FileKind kind;
    int64_t size;
    int64_t modified;
} FileInfo;

#define FILE_READ_LIMIT ((size_t)256 * 1024 * 1024)

int file_open(const char *path, FileMode mode, FileStream *result);
int file_close(FileStream *file);
int file_seek(FileStream *file, int64_t position, int origin);
int file_tell(FileStream *file, int64_t *position);
int file_flush(FileStream *file);
int file_read(FileStream *file, size_t count, bool to_end, FileBytes *result);
// A canceled read discards partial bytes. The caller still owns the stream
// and must close it, as a disk read may already have advanced its position.
int file_read_interruptible(FileStream *file, size_t count, bool to_end, struct SDL_AtomicInt *canceled,
                            FileBytes *result);
int file_read_into(FileStream *file, uint8_t *bytes, size_t count, size_t *read);
int file_write(FileStream *file, const uint8_t *bytes, size_t count);
int file_transfer(FileStream *input, FileStream *output);
int file_make_executable(FileStream *file);
int file_info(const char *path, FileInfo *info);
int file_info_nofollow(const char *path, FileInfo *info);
int file_list(const char *path, FileNames *names);
void file_names_destroy(FileNames *names);
int file_mkdir(const char *path, bool parents);
int file_mkdir_new(const char *path);
int file_remove(const char *path);
int file_move(const char *from, const char *to);
int file_stage(const char *path, StagedFile *staged);
int file_commit(StagedFile *staged, const char *destination);
int file_commit_new(StagedFile *staged, const char *destination);
void file_discard(StagedFile *staged);
// Closes input. On failure, source_error distinguishes input errors from destination errors.
int file_copy(FileStream *input, const char *destination, bool *source_error);
int file_replace_bytes(const char *path, const uint8_t *data, size_t size);
char *file_project_asset_path(const char *root, Text name);
int file_userdata(Text game, char **path);

#endif
