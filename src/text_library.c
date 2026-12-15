#include "text_library.h"
#include "string_value.h"

#include <string.h>
#include <unicode/uchar.h>
#include <unicode/utf8.h>

static const char *string_from_text(Text text, Value *result)
{
    StringBuilder builder = {0};
    if (!string_builder_append(&builder, text)) {
        string_builder_destroy(&builder);
        return "cannot allocate text result";
    }
    *result = string_builder_finish(&builder);
    return NULL;
}

static Text span_text(Text source, size_t first, size_t end)
{
    return (Text){source.data + first, end - first};
}

static size_t find_text(Text source, Text pattern, size_t offset)
{
    if (pattern.length > source.length - offset) {
        return SIZE_MAX;
    }
    size_t last = source.length - pattern.length;
    while (offset <= last) {
        const char *start = memchr(source.data + offset, (unsigned char)pattern.data[0], last - offset + 1);
        if (!start) {
            break;
        }
        if (!memcmp(start, pattern.data, pattern.length)) {
            return (size_t)(start - source.data);
        }
        offset = (size_t)(start - source.data) + 1;
    }
    return SIZE_MAX;
}

static const char *trim_text(Value value, Value *result)
{
    Text text = value_string_text(value);
    if (text.length > INT32_MAX) {
        return "string exceeds the Unicode trimming length limit";
    }
    int32_t first = -1, end = 0;
    for (int32_t i = 0; i < (int32_t)text.length;) {
        int32_t offset = i;
        UChar32 point;
        U8_NEXT((const uint8_t *)text.data, i, (int32_t)text.length, point);
        if (point < 0) {
            return "string contains invalid UTF-8";
        }
        if (!u_isUWhiteSpace(point)) {
            if (first < 0) {
                first = offset;
            }
            end = i;
        }
    }
    if (first == 0 && (size_t)end == text.length) {
        *result = value;
        value_retain(value);
        return NULL;
    }
    return string_from_text(span_text(text, first < 0 ? 0 : (size_t)first, (size_t)end), result);
}

static const char *advance_points(Text text, int64_t points, size_t *offset)
{
    while (points-- > 0) {
        if (*offset == text.length) {
            return "string substring is out of bounds";
        }
        size_t width = utf8_width(text.data + *offset, text.length - *offset);
        if (!width) {
            return "string contains invalid UTF-8";
        }
        *offset += width;
    }
    return NULL;
}

static const char *substring(Text text, int64_t first, int64_t length, Value *result)
{
    if (first < 0 || length < 0) {
        return "substring start and length must be nonnegative";
    }
    size_t offset = 0;
    const char *failure = advance_points(text, first, &offset);
    size_t end = offset;
    if (!failure) {
        failure = advance_points(text, length, &end);
    }
    return failure ? failure : string_from_text(span_text(text, offset, end), result);
}

static bool append_repeated(StringBuilder *builder, Text text, int64_t repetitions)
{
    if (!text.length) {
        return true;
    }
    if ((uint64_t)repetitions > SIZE_MAX / text.length) {
        return false;
    }
    for (int64_t i = 0; i < repetitions; ++i) {
        if (!string_builder_append(builder, text)) {
            return false;
        }
    }
    return true;
}

static const char *repeat_text(Text text, int64_t repetitions, Value *result)
{
    if (repetitions < 0) {
        return "repeat count must be nonnegative";
    }
    StringBuilder builder = {0};
    if (!append_repeated(&builder, text, repetitions)) {
        string_builder_destroy(&builder);
        return "cannot allocate repeated text";
    }
    *result = string_builder_finish(&builder);
    return NULL;
}

static const char *pad_text(Value value, int64_t length, Text padding, bool left, Value *result)
{
    if (length < 0 || !padding.length || utf8_width(padding.data, padding.length) != padding.length) {
        return "padding requires a nonnegative length and one padding code point";
    }
    int64_t count;
    Text text = value_string_text(value);
    const char *failure = string_length(text, &count);
    if (failure) {
        return failure;
    }
    if (length <= count) {
        *result = value;
        value_retain(value);
        return NULL;
    }
    int64_t repetitions = length - count;
    StringBuilder builder = {0};
    if ((left && !append_repeated(&builder, padding, repetitions)) ||
        !string_builder_append(&builder, text) ||
        (!left && !append_repeated(&builder, padding, repetitions))) {
        string_builder_destroy(&builder);
        return "cannot allocate padded text";
    }
    *result = string_builder_finish(&builder);
    return NULL;
}

static const char *replace_text(Value value, Text pattern, Text replacement, Value *result)
{
    if (!pattern.length) {
        return "replace requires a nonempty search string";
    }
    Text text = value_string_text(value);
    size_t match = find_text(text, pattern, 0);
    if (match == SIZE_MAX || text_equal(pattern, replacement)) {
        *result = value;
        value_retain(value);
        return NULL;
    }
    StringBuilder builder = {0};
    size_t start = 0;
    for (;;) {
        size_t end = match == SIZE_MAX ? text.length : match;
        if (!string_builder_append(&builder, span_text(text, start, end)) ||
            (match != SIZE_MAX && !string_builder_append(&builder, replacement))) {
            string_builder_destroy(&builder);
            return "cannot allocate replacement text";
        }
        if (match == SIZE_MAX) {
            break;
        }
        start = match + pattern.length;
        match = find_text(text, pattern, start);
    }
    *result = string_builder_finish(&builder);
    return NULL;
}

static const char *split_text(Heap *heap, Text text, Text separator, uint64_t frame, AllocationSite site, Value *result)
{
    if (!separator.length) {
        return "split requires a nonempty separator";
    }
    Value array;
    HeapStatus status = heap_make_array(heap, TYPE_STRING, 0, frame, site, &array);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    size_t start = 0;
    for (;;) {
        size_t match = find_text(text, separator, start);
        Value part = {0};
        const char *failure = string_from_text(span_text(text, start, match == SIZE_MAX ? text.length : match), &part);
        if (!failure) {
            status = heap_array_add(heap, array, part, false);
            if (status != HEAP_OK) {
                failure = heap_status_message(status);
            }
        }
        value_release(part);
        if (failure) {
            heap_free(heap, array);
            return failure;
        }
        if (match == SIZE_MAX) {
            break;
        }
        start = match + separator.length;
    }
    *result = array;
    return NULL;
}

static const char *join_text(Heap *heap, Value array, Text separator, Value *result)
{
    size_t count;
    HeapStatus status = heap_count(heap, array, &count);
    if (status != HEAP_OK) {
        return heap_status_message(status);
    }
    StringBuilder builder = {0};
    const char *failure = NULL;
    for (size_t i = 0; i < count; ++i) {
        Value value;
        status = heap_array_get(heap, array, i, &value);
        if (status != HEAP_OK) {
            failure = heap_status_message(status);
        } else if (value_type(value) != TYPE_STRING) {
            failure = "join requires an array of strings";
        } else if ((i && !string_builder_append(&builder, separator)) ||
                   !string_builder_append(&builder, value_string_text(value))) {
            failure = "cannot allocate joined text";
        }
        if (failure) {
            string_builder_destroy(&builder);
            return failure;
        }
    }
    *result = string_builder_finish(&builder);
    return NULL;
}

const char *text_apply(Heap *heap, NativeId operation, const Value *args, uint64_t frame,
                       AllocationSite site, Value *result)
{
    if (operation == NATIVE_TEXT_JOIN) {
        return join_text(heap, args[0], value_string_text(args[1]), result);
    }
    Text text = value_string_text(args[0]);
    switch (operation) {
    case NATIVE_TEXT_UPPER: return string_change_case(args[0], STRING_UPPER, result);
    case NATIVE_TEXT_LOWER: return string_change_case(args[0], STRING_LOWER, result);
    case NATIVE_TEXT_TRIM: return trim_text(args[0], result);
    case NATIVE_TEXT_STARTS_WITH: case NATIVE_TEXT_ENDS_WITH: {
        Text part = value_string_text(args[1]);
        size_t offset = operation == NATIVE_TEXT_STARTS_WITH || part.length > text.length ? 0 : text.length - part.length;
        *result = value_bool(part.length <= text.length && !memcmp(text.data + offset, part.data, part.length));
        return NULL;
    }
    case NATIVE_TEXT_SUBSTRING: return substring(text, args[1].as.integer, args[2].as.integer, result);
    case NATIVE_TEXT_REPEAT: return repeat_text(text, args[1].as.integer, result);
    case NATIVE_TEXT_PAD_LEFT: case NATIVE_TEXT_PAD_RIGHT:
        return pad_text(args[0], args[1].as.integer, value_string_text(args[2]), operation == NATIVE_TEXT_PAD_LEFT, result);
    case NATIVE_TEXT_REPLACE:
        return replace_text(args[0], value_string_text(args[1]), value_string_text(args[2]), result);
    case NATIVE_TEXT_SPLIT:
        return split_text(heap, text, value_string_text(args[1]), frame, site, result);
    default:
        return "invalid text operation";
    }
}
