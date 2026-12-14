#include "compression.h"
#include "binary.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <zip.h>
#include <zlib.h>
#include <zstd.h>

_Static_assert(UINT_MAX >= COMPRESSION_LIMIT, "compression requires a zlib uInt of at least 32 bits");

CompressionFormat compression_format(Text name)
{
    static const char *const names[] = {"auto", "zstd", "gzip", "zip", "store"};
    for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
        if (text_equal(name, text_from_cstr(names[i]))) {
            return (CompressionFormat)i;
        }
    }
    return COMPRESSION_INVALID;
}

const char *compression_level(CompressionFormat format, int64_t level, bool default_level, int *result)
{
    switch (format) {
    case COMPRESSION_ZSTD:
        if (!default_level && (level < -5 || level > ZSTD_maxCLevel())) {
            return "Zstandard level must be between -5 and the library maximum";
        }
        *result = default_level ? ZSTD_CLEVEL_DEFAULT : (int)level;
        return NULL;
    case COMPRESSION_GZIP: case COMPRESSION_ZIP:
        if (!default_level && (level < 0 || level > 9)) {
            return "gzip and ZIP levels must be within 0..9";
        }
        *result = default_level ? 6 : (int)level;
        return NULL;
    case COMPRESSION_STORE:
        if (!default_level && level) {
            return "store format accepts only compression level zero";
        }
        *result = 0;
        return NULL;
    default: return "compression format must be zstd, gzip, zip or store";
    }
}

static const char *append_data(FileBytes *output, const uint8_t *bytes, size_t count, size_t limit)
{
    if (count > limit - output->count) {
        return "compression output exceeds the configured limit";
    }
    if (count) {
        if (!reserve(&output->data, &output->capacity, output->count + count, 1)) {
            return "out of memory allocating compression output";
        }
        memcpy(output->data + output->count, bytes, count);
        output->count += count;
    }
    return NULL;
}

static const char *allocate_output(size_t size, size_t limit, FileBytes *output)
{
    if (size > limit) {
        return "compression output exceeds the configured limit";
    }
    if (size) {
        output->data = malloc(size);
        if (!output->data) {
            return "out of memory allocating compression output";
        }
    }
    output->capacity = size;
    return NULL;
}

static const char *encode_zstd(const uint8_t *data, size_t size, int level, size_t limit, FileBytes *output)
{
    if (!limit) {
        return "compression output exceeds the configured limit";
    }
    size_t bound = ZSTD_compressBound(size);
    const char *failure = allocate_output(bound < limit ? bound : limit, limit, output);
    if (failure) {
        return failure;
    }
    ZSTD_CCtx *context = ZSTD_createCCtx();
    if (!context) {
        return "out of memory initializing Zstandard";
    }
    size_t result = ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, level);
    if (!ZSTD_isError(result)) {
        result = ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, 1);
    }
    if (!ZSTD_isError(result)) {
        result = ZSTD_compress2(context, output->data, output->capacity, data, size);
    }
    ZSTD_freeCCtx(context);
    if (ZSTD_isError(result)) {
        return ZSTD_getErrorName(result);
    }
    output->count = result;
    return NULL;
}

static const char *decode_zstd(const uint8_t *data, size_t size, size_t limit, FileBytes *output)
{
    ZSTD_DCtx *context = ZSTD_createDCtx();
    if (!context) {
        return "out of memory initializing Zstandard";
    }
    size_t status = ZSTD_DCtx_setParameter(context, ZSTD_d_windowLogMax, 28);
    const char *failure = ZSTD_isError(status) ? ZSTD_getErrorName(status) : NULL;
    ZSTD_inBuffer input = {data, size, 0};
    uint8_t buffer[32768];
    while (!failure) {
        size_t before = input.pos;
        ZSTD_outBuffer block = {buffer, sizeof buffer, 0};
        status = ZSTD_decompressStream(context, &block, &input);
        if (ZSTD_isError(status)) {
            failure = ZSTD_getErrorName(status);
            break;
        }
        failure = append_data(output, buffer, block.pos, limit);
        if (status == 0 && input.pos == input.size) {
            break;
        }
        if (!failure && before == input.pos && !block.pos) {
            failure = "truncated Zstandard frame";
        }
    }
    ZSTD_freeDCtx(context);
    return failure;
}

static const char *encode_gzip(const uint8_t *data, size_t size, int level, size_t limit, FileBytes *output)
{
    if (!limit) {
        return "compression output exceeds the configured limit";
    }
    z_stream stream = {0};
    if (deflateInit2(&stream, level, Z_DEFLATED, MAX_WBITS + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return "cannot initialize gzip encoder";
    }
    gz_header header = {0};
    header.os = 255;
    int status = deflateSetHeader(&stream, &header);
    size_t bound = (size_t)deflateBound(&stream, (uLong)size);
    const char *failure = status == Z_OK ? allocate_output(bound < limit ? bound : limit, limit, output) :
                                          "cannot configure gzip header";
    if (!failure) {
        stream.next_in = (Bytef *)data;
        stream.avail_in = (uInt)size;
        stream.next_out = output->data;
        stream.avail_out = (uInt)output->capacity;
        status = deflate(&stream, Z_FINISH);
        if (status == Z_STREAM_END) {
            output->count = stream.total_out;
        } else {
            failure = stream.avail_out == 0 ? "compression output exceeds the configured limit" :
                                              "gzip compression failed";
        }
    }
    deflateEnd(&stream);
    return failure;
}

static const char *decode_gzip(const uint8_t *data, size_t size, size_t limit, FileBytes *output)
{
    z_stream stream = {0};
    if (inflateInit2(&stream, MAX_WBITS + 16) != Z_OK) {
        return "cannot initialize gzip decoder";
    }
    stream.next_in = (Bytef *)data;
    stream.avail_in = (uInt)size;
    const char *failure = NULL;
    uint8_t buffer[32768];
    unsigned members = 0;
    while (!failure) {
        uInt before = stream.avail_in;
        stream.next_out = buffer;
        stream.avail_out = sizeof buffer;
        int status = inflate(&stream, Z_NO_FLUSH);
        if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) {
            failure = "invalid gzip data or checksum";
            break;
        }
        size_t got = sizeof buffer - stream.avail_out;
        failure = append_data(output, buffer, got, limit);
        if (status == Z_STREAM_END) {
            if (failure || !stream.avail_in) {
                break;
            }
            if (++members == 16384) {
                failure = "gzip member limit exceeded";
            } else if (inflateReset2(&stream, MAX_WBITS + 16) != Z_OK) {
                failure = "cannot reset gzip decoder";
            }
        } else if (!failure && before == stream.avail_in && !got) {
            failure = "truncated gzip member";
        }
    }
    inflateEnd(&stream);
    return failure;
}

static zip_t *open_zip_buffer(const uint8_t *data, size_t size, int flags, zip_source_t **retained)
{
    zip_error_t error;
    zip_error_init(&error);
    zip_source_t *source = zip_source_buffer_create(data, size, 0, &error);
    zip_t *zip = source ? zip_open_from_source(source, flags, &error) : NULL;
    if (!zip) {
        zip_source_free(source);
    } else if (retained) {
        zip_source_keep(source);
        *retained = source;
    }
    zip_error_fini(&error);
    return zip;
}

static const char *read_zip_source(zip_source_t *source, size_t limit, FileBytes *output)
{
    zip_stat_t info;
    zip_stat_init(&info);
    if (zip_source_stat(source, &info) != 0 || !(info.valid & ZIP_STAT_SIZE)) {
        return "cannot determine encoded ZIP size";
    }
    if (info.size > limit) {
        return "compression output exceeds the configured limit";
    }
    const char *failure = allocate_output((size_t)info.size, limit, output);
    if (failure) {
        return failure;
    }
    if (zip_source_open(source) != 0) {
        return "cannot read encoded ZIP data";
    }
    while (output->count < output->capacity) {
        zip_int64_t got = zip_source_read(source, output->data + output->count, output->capacity - output->count);
        if (got <= 0) {
            failure = "cannot read encoded ZIP data";
            break;
        }
        output->count += (size_t)got;
    }
    if (zip_source_close(source) != 0 && !failure) {
        failure = "cannot close encoded ZIP data";
    }
    return failure;
}

static const char *encode_zip(const uint8_t *data, size_t size, int level, size_t limit, FileBytes *output)
{
    zip_source_t *destination;
    zip_t *archive = open_zip_buffer(NULL, 0, ZIP_CREATE | ZIP_TRUNCATE, &destination);
    if (!archive) {
        return "cannot initialize ZIP encoder";
    }
    zip_source_t *payload = zip_source_buffer(archive, data, size, 0);
    zip_int64_t member = payload ? zip_file_add(archive, "payload", payload, ZIP_FL_ENC_UTF_8) : -1;
    const char *failure = NULL;
    if (member < 0) {
        zip_source_free(payload);
        failure = "cannot add ZIP payload";
    } else if (zip_set_file_compression(archive, (zip_uint64_t)member, level ? ZIP_CM_DEFLATE : ZIP_CM_STORE,
                                        (zip_uint32_t)level) != 0 ||
               zip_file_set_dostime(archive, (zip_uint64_t)member, 0, 33, 0) != 0) {
        failure = "cannot configure ZIP payload";
    }
    if (failure || zip_close(archive) != 0) {
        zip_discard(archive);
        failure = failure ? failure : "ZIP compression failed";
    } else {
        failure = read_zip_source(destination, limit, output);
    }
    zip_source_free(destination);
    return failure;
}

static const char *decode_zip_payload(zip_t *archive, size_t limit, FileBytes *output)
{
    zip_stat_t info;
    zip_stat_init(&info);
    if (zip_get_num_entries(archive, 0) != 1 || zip_stat_index(archive, 0, 0, &info) != 0 ||
        (info.valid & (ZIP_STAT_NAME | ZIP_STAT_SIZE | ZIP_STAT_COMP_METHOD | ZIP_STAT_ENCRYPTION_METHOD)) !=
            (ZIP_STAT_NAME | ZIP_STAT_SIZE | ZIP_STAT_COMP_METHOD | ZIP_STAT_ENCRYPTION_METHOD)) {
        return "ZIP buffer must contain exactly one file";
    }
    size_t name_size = strlen(info.name);
    if (!name_size || info.name[name_size - 1] == '/' || info.encryption_method != ZIP_EM_NONE ||
        (info.comp_method != ZIP_CM_STORE && info.comp_method != ZIP_CM_DEFLATE)) {
        return "ZIP buffer has an unsupported payload";
    }
    if (info.size > limit) {
        return "compression output exceeds the configured limit";
    }
    const char *failure = allocate_output((size_t)info.size, limit, output);
    if (failure) {
        return failure;
    }
    zip_file_t *file = zip_fopen_index(archive, 0, 0);
    if (!file) {
        return "cannot open ZIP payload";
    }
    while (output->count < output->capacity) {
        zip_int64_t got = zip_fread(file, output->data + output->count, output->capacity - output->count);
        if (got <= 0) {
            failure = "invalid ZIP payload or checksum";
            break;
        }
        output->count += (size_t)got;
    }
    uint8_t extra;
    if (!failure && zip_fread(file, &extra, 1) != 0) {
        failure = "invalid ZIP payload or checksum";
    }
    if (zip_fclose(file) != 0 && !failure) {
        failure = "invalid ZIP payload or checksum";
    }
    return failure;
}

static const char *decode_zip(const uint8_t *data, size_t size, size_t limit, FileBytes *output)
{
    zip_t *archive = open_zip_buffer(data, size, ZIP_RDONLY | ZIP_CHECKCONS, NULL);
    if (!archive) {
        return "invalid ZIP archive";
    }
    const char *failure = decode_zip_payload(archive, limit, output);
    zip_discard(archive);
    return failure;
}

static CompressionFormat guess_format(const uint8_t *data, size_t size)
{
    if (size >= 4) {
        uint64_t signature = binary_load_word(data, 4, true);
        if (signature == UINT32_C(0xfd2fb528) || (signature & UINT32_C(0xfffffff0)) == UINT32_C(0x184d2a50)) {
            return COMPRESSION_ZSTD;
        }
        if (signature == UINT32_C(0x04034b50) || signature == UINT32_C(0x06054b50)) {
            return COMPRESSION_ZIP;
        }
    }
    return size >= 2 && data[0] == 0x1f && data[1] == 0x8b ? COMPRESSION_GZIP : COMPRESSION_INVALID;
}

const char *compression_encode(CompressionFormat format, const uint8_t *data, size_t size,
                               int64_t level, bool default_level, size_t limit, FileBytes *result)
{
    if (size > COMPRESSION_LIMIT || limit > COMPRESSION_LIMIT) {
        return "compression input or limit exceeds 256 MiB";
    }
    FileBytes output = {0};
    int resolved;
    const char *failure = compression_level(format, level, default_level, &resolved);
    if (failure) {
        return failure;
    }
    switch (format) {
    case COMPRESSION_ZSTD:
        failure = encode_zstd(data, size, resolved, limit, &output);
        break;
    case COMPRESSION_GZIP: failure = encode_gzip(data, size, resolved, limit, &output); break;
    case COMPRESSION_ZIP: failure = encode_zip(data, size, resolved, limit, &output); break;
    default: failure = append_data(&output, data, size, limit); break;
    }
    if (failure) {
        free(output.data);
    } else {
        *result = output;
    }
    return failure;
}

const char *compression_decode(CompressionFormat format, const uint8_t *data, size_t size,
                               size_t limit, FileBytes *result)
{
    if (size > COMPRESSION_LIMIT || limit > COMPRESSION_LIMIT) {
        return "compression input or limit exceeds 256 MiB";
    }
    if (format == COMPRESSION_AUTO) {
        format = guess_format(data, size);
    }
    FileBytes output = {0};
    const char *failure;
    switch (format) {
    case COMPRESSION_ZSTD: failure = decode_zstd(data, size, limit, &output); break;
    case COMPRESSION_GZIP: failure = decode_gzip(data, size, limit, &output); break;
    case COMPRESSION_ZIP: failure = decode_zip(data, size, limit, &output); break;
    case COMPRESSION_STORE: failure = append_data(&output, data, size, limit); break;
    default: return "unknown compressed format";
    }
    if (failure) {
        free(output.data);
    } else {
        *result = output;
    }
    return failure;
}
