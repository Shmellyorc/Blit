#include "string_value.h"

#include <stdlib.h>
#include <string.h>
#include <unicode/ucasemap.h>

struct String {
    size_t references;
    size_t length;
    size_t capacity;
    char data[];
};

Text string_text(const String *string)
{
    return (Text){string->data, string->length};
}

void string_retain(String *string)
{
    ++string->references;
}

void string_release(String *string)
{
    if (--string->references == 0) {
        free(string);
    }
}

Text value_string_text(Value value)
{
    if (value.kind == VALUE_DYNAMIC_STRING) {
        return (Text){value.as.dynamic_string.storage->data, value.as.dynamic_string.length};
    }
    return value.as.string;
}

static Value dynamic_string(String *storage)
{
    return (Value){VALUE_DYNAMIC_STRING, {.dynamic_string = {storage, storage->length}}};
}

static String *reserve_string(String *string, size_t needed)
{
    size_t capacity = string ? string->capacity : 32;
    const size_t maximum = SIZE_MAX - sizeof(String);
    while (capacity < needed) {
        capacity = capacity <= maximum / 2 ? capacity * 2 : maximum;
    }
    String *grown = realloc(string, sizeof *string + capacity);
    if (grown) {
        grown->references = 1;
        grown->capacity = capacity;
    }
    return grown;
}

bool string_builder_append(StringBuilder *builder, Text part)
{
    if (!part.length) {
        return true;
    }
    String *string = builder->string;
    size_t length = string ? string->length : 0;
    if (part.length > SIZE_MAX - sizeof(String) - length) {
        return false;
    }
    size_t needed = length + part.length;
    if (!string || needed > string->capacity) {
        string = reserve_string(string, needed);
        if (!string) {
            return false;
        }
        builder->string = string;
    }
    memcpy(string->data + length, part.data, part.length);
    string->length = needed;
    return true;
}

bool string_concat(Value left, Value right, Value *result)
{
    Text a = value_string_text(left);
    Text b = value_string_text(right);
    if (!a.length || !b.length) {
        *result = a.length ? left : right;
        value_retain(*result);
        return true;
    }
    if (a.length > SIZE_MAX - sizeof(String) || b.length > SIZE_MAX - sizeof(String) - a.length) {
        return false;
    }
    size_t needed = a.length + b.length;
    String *string = left.kind == VALUE_DYNAMIC_STRING ? left.as.dynamic_string.storage : NULL;
    // Each value retains its own immutable prefix. Only extend the longest
    // prefix into unused bytes. A fork or a growth never moves published data.
    if (string && a.length == string->length && needed <= string->capacity) {
        string_retain(string);
    } else {
        string = reserve_string(NULL, needed);
        if (!string) {
            return false;
        }
        memcpy(string->data, a.data, a.length);
    }
    memcpy(string->data + a.length, b.data, b.length);
    string->length = needed;
    *result = dynamic_string(string);
    return true;
}

Value string_builder_finish(StringBuilder *builder)
{
    String *string = builder->string;
    *builder = (StringBuilder){0};
    return string ? dynamic_string(string) : value_string(text_from_cstr(""));
}

void string_builder_destroy(StringBuilder *builder)
{
    free(builder->string);
    *builder = (StringBuilder){0};
}

static const char *map_case(UCaseMap *mapping, Text text, StringCase which, Value *result)
{
    if (text.length > INT32_MAX) {
        return "string exceeds the Unicode casing length limit";
    }
    static int32_t (*const operations[])(const UCaseMap *, char *, int32_t, const char *, int32_t, UErrorCode *) = {
        [STRING_UPPER] = ucasemap_utf8ToUpper,
        [STRING_LOWER] = ucasemap_utf8ToLower,
        [STRING_FOLD] = ucasemap_utf8FoldCase,
    };
    UErrorCode error = U_ZERO_ERROR;
    int32_t length = operations[which](mapping, NULL, 0, text.data, (int32_t)text.length, &error);
    if ((U_FAILURE(error) && error != U_BUFFER_OVERFLOW_ERROR) || length < 0) {
        return "Unicode casing failed";
    }
    if (!length) {
        *result = value_string(text_from_cstr(""));
        return NULL;
    }
    String *output = malloc(sizeof *output + (size_t)length);
    if (!output) {
        return "cannot allocate Unicode casing result";
    }
    error = U_ZERO_ERROR;
    int32_t written = operations[which](mapping, output->data, length, text.data, (int32_t)text.length, &error);
    if (U_FAILURE(error) || written != length) {
        free(output);
        return "Unicode casing failed";
    }
    output->length = (size_t)length;
    output->references = 1;
    output->capacity = output->length;
    *result = dynamic_string(output);
    return NULL;
}

const char *string_change_case(Value string, StringCase map, Value *result)
{
    UErrorCode error = U_ZERO_ERROR;
    UCaseMap *mapping = ucasemap_open("", U_FOLD_CASE_DEFAULT, &error);
    if (U_FAILURE(error) || !mapping) {
        return "cannot initialize Unicode casing";
    }
    const char *failure = map_case(mapping, value_string_text(string), map, result);
    ucasemap_close(mapping);
    return failure;
}

const char *string_equals(Value left, Value right, bool ignore_case, bool *equal)
{
    Text a = value_string_text(left);
    Text b = value_string_text(right);
    *equal = text_equal(a, b);
    if (*equal || !ignore_case) {
        return NULL;
    }
    UErrorCode error = U_ZERO_ERROR;
    UCaseMap *mapping = ucasemap_open("", U_FOLD_CASE_DEFAULT, &error);
    if (U_FAILURE(error) || !mapping) {
        return "cannot initialize Unicode casing";
    }
    Value folded_a = {0};
    Value folded_b = {0};
    const char *failure = map_case(mapping, a, STRING_FOLD, &folded_a);
    if (!failure) {
        failure = map_case(mapping, b, STRING_FOLD, &folded_b);
    }
    if (!failure) {
        *equal = text_equal(value_string_text(folded_a), value_string_text(folded_b));
    }
    value_release(folded_a);
    value_release(folded_b);
    ucasemap_close(mapping);
    return failure;
}

const char *string_index(Value value, Value index, const Value *fallback, Value *result, bool *allocation_failed)
{
    *allocation_failed = false;
    if (value_type(value) != TYPE_STRING) {
        return "indexing requires a string";
    }
    int64_t position;
    if (!value_as_integer(index, &position) || position < 0) {
        return "string index must be a nonnegative exact integer";
    }
    Text text = value_string_text(value);
    for (size_t offset = 0; offset < text.length;) {
        size_t width = utf8_width(text.data + offset, text.length - offset);
        if (!width) {
            return "string contains invalid UTF-8";
        }
        if (!position) {
            Text character = {text.data + offset, width};
            if (value.kind == VALUE_STRING) {
                *result = value_string(character);
            } else {
                StringBuilder builder = {0};
                if (!string_builder_append(&builder, character)) {
                    *allocation_failed = true;
                    return "cannot allocate indexed string";
                }
                *result = string_builder_finish(&builder);
            }
            return NULL;
        }
        --position;
        offset += width;
    }
    if (!fallback) {
        return "string index out of bounds";
    }
    *result = *fallback;
    value_retain(*result);
    return NULL;
}

const char *string_length(Text text, int64_t *result)
{
    int64_t count = 0;
    for (size_t offset = 0; offset < text.length;) {
        size_t width = utf8_width(text.data + offset, text.length - offset);
        if (!width) {
            return "string contains invalid UTF-8";
        }
        if (count == INT64_MAX) {
            return "string length exceeds the signed 64-bit range";
        }
        ++count;
        offset += width;
    }
    *result = count;
    return NULL;
}

const char *string_count(Value value, Value *result)
{
    int64_t count;
    const char *error = string_length(value_string_text(value), &count);
    if (!error) {
        *result = value_integer(count);
    }
    return error;
}
