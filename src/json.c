#include "json.h"
#include "string_value.h"

#include <math.h>
#include <string.h>

enum { JSON_DEPTH = 128, JSON_MEMBERS = 4096, JSON_VALUES = 1048576 };
#define JSON_SIZE ((size_t)64 * 1024 * 1024)

typedef struct {
    Heap *heap;
    Text text;
    size_t offset;
    size_t remaining;
    uint64_t frame;
    AllocationSite site;
    FileStream *stream;
    char *buffer;
    size_t base;
    bool finished;
    int read_error;
    JsonProjection project;
    void *context;
} Reader;

typedef struct {
    Heap *heap;
    StringBuilder text;
    ObjectHandle ancestors[JSON_DEPTH];
    size_t length;
    size_t remaining;
    size_t limit;
    bool pretty;
} Writer;

enum { JSON_BLOCK = 16384 };

static size_t available(const Reader *reader)
{
    return reader->text.length - (reader->offset - reader->base);
}

static const char *current_text(const Reader *reader)
{
    return reader->text.data + (reader->offset - reader->base);
}

static bool ensure_input(Reader *reader, size_t count)
{
    while (available(reader) < count && reader->stream && !reader->finished) {
        size_t tail = available(reader);
        memmove(reader->buffer, current_text(reader), tail);
        reader->base = reader->offset;
        size_t read = 0;
        reader->read_error = file_read_into(reader->stream, (uint8_t *)reader->buffer + tail, JSON_BLOCK - tail, &read);
        reader->text.length = tail + read;
        reader->finished = !read || reader->read_error || reader->base + reader->text.length > FILE_READ_LIMIT;
    }
    return available(reader) >= count;
}

static unsigned char peek(Reader *reader)
{
    return ensure_input(reader, 1) ? (unsigned char)*current_text(reader) : 0;
}

static bool consume(Reader *reader, unsigned char token)
{
    if (peek(reader) != token) {
        return false;
    }
    ++reader->offset;
    return true;
}

static void whitespace(Reader *reader)
{
    unsigned char c = peek(reader);
    while (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++reader->offset;
        c = peek(reader);
    }
}

static bool match_word(Reader *reader, Text word)
{
    if (!ensure_input(reader, word.length) || memcmp(current_text(reader), word.data, word.length) != 0) {
        return false;
    }
    reader->offset += word.length;
    return true;
}

static bool digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

typedef struct {
    char local[64];
    size_t length;
    StringBuilder excess;
    bool failed;
} NumberToken;

static void take_number_character(Reader *reader, NumberToken *token)
{
    if (token && !token->failed) {
        if (token->length < sizeof token->local) {
            token->local[token->length] = *current_text(reader);
        } else {
            if (token->length == sizeof token->local) {
                token->failed = !string_builder_append(&token->excess, (Text){token->local, token->length});
            }
            if (!token->failed) {
                token->failed = !string_builder_append(&token->excess, (Text){current_text(reader), 1});
            }
        }
        ++token->length;
    }
    ++reader->offset;
}

static const char *scan_number(Reader *reader, NumberToken *token)
{
    if (peek(reader) == '-') {
        take_number_character(reader, token);
    }
    if (!digit(peek(reader))) {
        return "expected a digit after the sign";
    }
    if (peek(reader) == '0') {
        take_number_character(reader, token);
        if (digit(peek(reader))) {
            return "leading zero in JSON number";
        }
    } else {
        while (digit(peek(reader))) {
            take_number_character(reader, token);
        }
    }
    if (peek(reader) == '.') {
        take_number_character(reader, token);
        if (!digit(peek(reader))) {
            return "expected a digit after the decimal point";
        }
        while (digit(peek(reader))) {
            take_number_character(reader, token);
        }
    }
    if (peek(reader) == 'e' || peek(reader) == 'E') {
        take_number_character(reader, token);
        if (peek(reader) == '+' || peek(reader) == '-') {
            take_number_character(reader, token);
        }
        if (!digit(peek(reader))) {
            return "expected an exponent digit";
        }
        while (digit(peek(reader))) {
            take_number_character(reader, token);
        }
    }
    return token && token->failed ? "out of memory" : NULL;
}

static const char *read_number(Reader *reader, Value *result)
{
    const char *initial = current_text(reader);
    size_t start = reader->offset;
    NumberToken token = {0};
    const char *failure = scan_number(reader, reader->stream && result ? &token : NULL);
    if (!failure && result) {
        Text source = {initial, reader->offset - start};
        if (reader->stream) {
            source = token.length <= sizeof token.local ? (Text){token.local, token.length} : string_text(token.excess.string);
        }
        failure = value_convert(value_string(source), text_from_cstr("number"), result);
    }
    string_builder_destroy(&token.excess);
    return failure;
}

static bool hex_word(Reader *reader, uint32_t *result)
{
    uint32_t code = 0;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned char c = peek(reader);
        int value = digit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                    c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (value < 0) {
            return false;
        }
        code = (code << 4) | (uint32_t)value;
        ++reader->offset;
    }
    *result = code;
    return true;
}

static size_t utf8_write(uint32_t code, unsigned char bytes[4])
{
    if (code < 0x80) {
        bytes[0] = (unsigned char)code;
        return 1;
    }
    unsigned size = code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    for (unsigned i = size - 1; i > 0; --i) {
        bytes[i] = (unsigned char)(0x80 | (code & 0x3f));
        code >>= 6;
    }
    static const unsigned char prefixes[] = {0xc0, 0xe0, 0xf0};
    bytes[0] = (unsigned char)(prefixes[size - 2] | code);
    return size;
}

static const char *read_escape(Reader *reader, StringBuilder *text)
{
    if (!ensure_input(reader, 1)) {
        return "incomplete JSON escape";
    }
    unsigned char escape = peek(reader);
    ++reader->offset;
    unsigned char bytes[4];
    size_t length = 1;
    switch (escape) {
    case '"': case '\\': case '/': bytes[0] = escape; break;
    case 'b': bytes[0] = '\b'; break;
    case 'f': bytes[0] = '\f'; break;
    case 'n': bytes[0] = '\n'; break;
    case 'r': bytes[0] = '\r'; break;
    case 't': bytes[0] = '\t'; break;
    case 'u': {
        uint32_t code;
        if (!hex_word(reader, &code)) {
            return "invalid JSON Unicode escape";
        }
        if (code >= 0xd800 && code <= 0xdbff) {
            uint32_t low;
            if (!consume(reader, '\\') || !consume(reader, 'u') || !hex_word(reader, &low) ||
                low < 0xdc00 || low > 0xdfff) {
                return "high surrogate requires a low surrogate";
            }
            code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
        } else if (code >= 0xdc00 && code <= 0xdfff) {
            return "unpaired low surrogate in JSON string";
        }
        length = utf8_write(code, bytes);
        break;
    }
    default: return "invalid JSON escape";
    }
    return !text || string_builder_append(text, (Text){(const char *)bytes, length}) ? NULL : "out of memory";
}

static const char *read_string(Reader *reader, Value *result)
{
    if (!consume(reader, '"')) {
        return "expected a JSON string";
    }
    StringBuilder text = {0};
    const char *failure = "unterminated JSON string";
    while (ensure_input(reader, 1)) {
        const char *start = current_text(reader);
        size_t length = 0, count = available(reader);
        while (length < count) {
            unsigned char next = (unsigned char)start[length];
            if (next == '"' || next == '\\' || next < 0x20) {
                break;
            }
            size_t width = utf8_width(start + length, count - length);
            if (!width) {
                break;
            }
            length += width;
        }
        if (result && !string_builder_append(&text, (Text){start, length})) {
            failure = "out of memory";
            break;
        }
        reader->offset += length;
        if (length == count) {
            continue;
        }
        unsigned char c = (unsigned char)*current_text(reader);
        if (c == '"' || c == '\\') {
            ++reader->offset;
            if (c == '"') {
                if (result) {
                    *result = string_builder_finish(&text);
                }
                return NULL;
            }
            const char *escape_error = read_escape(reader, result ? &text : NULL);
            if (escape_error) {
                failure = escape_error;
                break;
            }
        } else if (c < 0x20) {
            failure = "unescaped control character in JSON string";
            break;
        } else {
            if (available(reader) < 4 && reader->stream && !reader->finished) {
                ensure_input(reader, 4);
                if (utf8_width(current_text(reader), available(reader))) {
                    continue;
                }
            }
            failure = "invalid UTF-8 in JSON string";
            break;
        }
    }
    string_builder_destroy(&text);
    return failure;
}

static void release_decoded(Heap *heap, Value result)
{
    if (value_is_managed(result)) {
        heap_free(heap, result);
    } else {
        value_release(result);
    }
}

static const char *read_value(Reader *reader, unsigned depth, int projection, Value *result);

static const char *read_entry(Reader *reader, unsigned depth, int projection, bool object, size_t index, Value collection)
{
    bool keep = projection != JSON_PROJECT_SKIP;
    Value key = {0};
    if (object) {
        const char *failure = read_string(reader, keep ? &key : NULL);
        if (failure) {
            return failure;
        }
        whitespace(reader);
        if (!consume(reader, ':')) {
            value_release(key);
            return "expected ':' after JSON object name";
        }
    }
    if (reader->project && projection >= 0) {
        projection = reader->project(reader->context, projection, object, object ? value_string_text(key) : (Text){0}, index);
        keep = projection != JSON_PROJECT_SKIP;
    }
    Value value;
    const char *failure = read_value(reader, depth, projection, keep ? &value : NULL);
    if (!failure && keep) {
        HeapStatus status = object ? heap_dict_insert(reader->heap, collection, key, value, TYPE_ANY, true) :
                                     heap_array_add(reader->heap, collection, value, true);
        if (status == HEAP_OK) {
            value_release(value);
        } else {
            release_decoded(reader->heap, value);
            failure = status == HEAP_DUPLICATE_KEY ? "duplicate JSON object name" : heap_status_message(status);
        }
    }
    value_release(key);
    return failure;
}

static const char *read_collection(Reader *reader, unsigned depth, int projection, Value *result)
{
    if (depth >= JSON_DEPTH) {
        return "JSON nesting limit exceeded";
    }
    bool object = consume(reader, '{');
    if (!object) {
        consume(reader, '[');
    }
    unsigned char close = object ? '}' : ']';
    Value collection = {0};
    if (result) {
        HeapStatus status = object ? heap_make_dict(reader->heap, TYPE_STRING, TYPE_ANY, true,
                                                   reader->frame, reader->site, &collection) :
            heap_make_array(reader->heap, TYPE_ANY, 0, reader->frame, reader->site, &collection);
        if (status != HEAP_OK) {
            return heap_status_message(status);
        }
    }
    whitespace(reader);
    if (consume(reader, close)) {
        if (result) {
            *result = collection;
        }
        return NULL;
    }
    const char *failure = NULL;
    for (size_t members = 0;; ++members) {
        if (object && members == JSON_MEMBERS) {
            failure = "JSON object member limit exceeded";
            break;
        }
        failure = read_entry(reader, depth + 1, projection, object, members, collection);
        if (failure) {
            break;
        }
        whitespace(reader);
        if (consume(reader, close)) {
            if (result) {
                *result = collection;
            }
            return NULL;
        }
        if (!consume(reader, ',')) {
            failure = "expected ',' or closing delimiter after JSON entry";
            break;
        }
        whitespace(reader);
    }
    if (result) {
        heap_free(reader->heap, collection);
    }
    return failure;
}

static const char *read_value(Reader *reader, unsigned depth, int projection, Value *result)
{
    if (result) {
        if (!reader->remaining) {
            return "JSON value limit exceeded";
        }
        --reader->remaining;
    }
    whitespace(reader);
    unsigned char c = peek(reader);
    if (c == '[' || c == '{') {
        return read_collection(reader, depth, projection, result);
    }
    if (c == '"') {
        return read_string(reader, result);
    }
    if (c == '-' || digit(c)) {
        return read_number(reader, result);
    }
    if (match_word(reader, text_from_cstr("null"))) {
        if (result) {
            *result = (Value){.kind = VALUE_NIL};
        }
        return NULL;
    }
    if (match_word(reader, text_from_cstr("true"))) {
        if (result) {
            *result = value_bool(true);
        }
        return NULL;
    }
    if (match_word(reader, text_from_cstr("false"))) {
        if (result) {
            *result = value_bool(false);
        }
        return NULL;
    }
    return "expected a JSON value";
}

static const char *read_document(Reader *reader, int projection, Value *result, size_t *error_position)
{
    const char *failure = read_value(reader, 0, projection, result);
    bool loaded = !failure;
    if (loaded) {
        whitespace(reader);
        if (ensure_input(reader, 1)) {
            failure = "unexpected data after JSON value";
        }
    }
    if (reader->read_error) {
        failure = strerror(reader->read_error);
    } else if (reader->stream && reader->base + reader->text.length > FILE_READ_LIMIT) {
        failure = "JSON input size limit exceeded";
    }
    if (loaded && failure) {
        release_decoded(reader->heap, *result);
    }
    *error_position = reader->offset;
    return failure;
}

const char *json_parse(Heap *heap, Text input, uint64_t frame, AllocationSite site,
                       Value *result, size_t *error_position)
{
    if (input.length > JSON_SIZE) {
        *error_position = 0;
        return "JSON input size limit exceeded";
    }
    Reader reader = {.heap = heap, .text = input, .frame = frame, .site = site, .remaining = JSON_VALUES};
    return read_document(&reader, JSON_PROJECT_KEEP, result, error_position);
}

const char *json_read_projected(Heap *heap, FileStream *stream, uint64_t frame, AllocationSite site,
                                JsonProjection project, void *context, Value *result, size_t *error_position)
{
    char buffer[JSON_BLOCK];
    Reader reader = {.heap = heap, .text = {buffer, 0}, .frame = frame, .site = site, .remaining = JSON_VALUES,
                     .stream = stream, .buffer = buffer, .project = project, .context = context};
    match_word(&reader, text_from_cstr("\xef\xbb\xbf"));
    return read_document(&reader, 0, result, error_position);
}

static const char *write_text(Writer *writer, Text text)
{
    if (text.length > writer->limit - writer->length) {
        return "JSON output size limit exceeded";
    }
    if (!string_builder_append(&writer->text, text)) {
        return "out of memory";
    }
    writer->length += text.length;
    return NULL;
}

static const char *write_token(Writer *writer, char token)
{
    return write_text(writer, (Text){&token, 1});
}

static const char *write_string(Writer *writer, Text text)
{
    if (text.length > writer->limit - writer->length) {
        return "JSON output size limit exceeded";
    }
    const char *failure = write_token(writer, '"');
    size_t initial = 0;
    for (size_t i = 0; !failure && i < text.length;) {
        unsigned char c = (unsigned char)text.data[i];
        if (c == '"' || c == '\\' || c < 0x20) {
            failure = write_text(writer, (Text){text.data + initial, i - initial});
            const char hex[] = "0123456789abcdef";
            char escaped[] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            size_t length = sizeof escaped;
            if (c == '"' || c == '\\') {
                escaped[1] = (char)c;
                length = 2;
            }
            if (!failure) {
                failure = write_text(writer, (Text){escaped, length});
            }
            initial = ++i;
        } else {
            size_t width = utf8_width(text.data + i, text.length - i);
            if (!width) {
                return "invalid UTF-8 in JSON string";
            }
            i += width;
        }
    }
    if (!failure) {
        failure = write_text(writer, (Text){text.data + initial, text.length - initial});
    }
    return failure ? failure : write_token(writer, '"');
}

static const char *write_value(Writer *writer, Value value, unsigned depth);

static const char *indent(Writer *writer, unsigned depth)
{
    const char *failure = write_token(writer, '\n');
    for (unsigned i = 0; !failure && i < depth; ++i)
        failure = write_text(writer, text_from_cstr("  "));
    return failure;
}

static const char *write_collection(Writer *writer, Value value, unsigned depth)
{
    if (depth >= JSON_DEPTH) {
        return "JSON nesting limit exceeded";
    }
    for (unsigned i = 0; i < depth; ++i) {
        if (object_handle_equal(writer->ancestors[i], value.as.object.handle)) {
            return "cannot encode a cyclic collection as JSON";
        }
    }
    writer->ancestors[depth] = value.as.object.handle;
    bool object = value.kind == VALUE_DICT;
    size_t count;
    HeapStatus status = heap_count(writer->heap, value, &count);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    if (object && count > JSON_MEMBERS) {
        return "JSON object member limit exceeded";
    }
    uint32_t token;
    status = heap_iterator_open(writer->heap, value, false, &token);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    const char *failure = write_token(writer, object ? '{' : '[');
    bool separator = false;
    while (!failure) {
        bool available;
        Value key, entry;
        status = heap_iterator_next(writer->heap, token, &available, &key, &entry);
        if (status != HEAP_OK) {
            failure = heap_status_message(status);
            break;
        }
        if (!available) {
            break;
        }
        if (separator) {
            failure = write_token(writer, ',');
        }
        if (!failure && writer->pretty) failure = indent(writer, depth + 1);
        if (!failure && object) {
            failure = value_type(key) == TYPE_STRING ? write_string(writer, value_string_text(key)) :
                                                       "JSON object names must be strings";
            if (!failure) {
                failure = write_token(writer, ':');
            }
            if (!failure && writer->pretty) failure = write_token(writer, ' ');
        }
        if (!failure) {
            failure = write_value(writer, entry, depth + 1);
        }
        separator = true;
    }
    heap_iterator_close(writer->heap, token);
    if (!failure && writer->pretty && separator) failure = indent(writer, depth);
    return failure ? failure : write_token(writer, object ? '}' : ']');
}

static const char *write_value(Writer *writer, Value value, unsigned depth)
{
    if (!writer->remaining) {
        return "JSON value limit exceeded";
    }
    --writer->remaining;
    switch (value.kind) {
    case VALUE_NIL: return write_text(writer, text_from_cstr("null"));
    case VALUE_BOOL: return write_text(writer, text_from_cstr(value.as.boolean ? "true" : "false"));
    case VALUE_STRING: case VALUE_DYNAMIC_STRING: return write_string(writer, value_string_text(value));
    case VALUE_ARRAY: case VALUE_DICT: return write_collection(writer, value, depth);
    case VALUE_FLOAT: case VALUE_BYTE: case VALUE_SHORT: case VALUE_INT: {
        if (value.kind == VALUE_FLOAT && !isfinite(value.as.decimal)) {
            return "JSON numbers must be finite";
        }
        char buffer[VALUE_FORMAT_CAPACITY];
        return write_text(writer, value_format(value, buffer));
    }
    default: return "value type cannot be encoded as JSON";
    }
}

static const char *encode(Heap *heap, Value input, size_t limit, bool pretty, Value *result)
{
    Writer writer = {.heap = heap, .remaining = JSON_VALUES, .limit = limit < JSON_SIZE ? limit : JSON_SIZE,
                     .pretty = pretty};
    const char *failure = write_value(&writer, input, 0);
    if (!failure && pretty) failure = write_token(&writer, '\n');
    if (failure) {
        string_builder_destroy(&writer.text);
    } else {
        *result = string_builder_finish(&writer.text);
    }
    return failure;
}

const char *json_encode_limit(Heap *heap, Value input, size_t limit, Value *result)
{
    return encode(heap, input, limit, false, result);
}

const char *json_encode_pretty(Heap *heap, Value input, size_t limit, Value *result)
{
    return encode(heap, input, limit, true, result);
}

const char *json_encode(Heap *heap, Value input, Value *result)
{
    return json_encode_limit(heap, input, JSON_SIZE, result);
}
