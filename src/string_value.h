#ifndef BLIT_STRING_VALUE_H
#define BLIT_STRING_VALUE_H

#include "value.h"

typedef struct {
    String *string;
    size_t capacity;
} StringBuilder;

typedef enum { STRING_UPPER, STRING_LOWER, STRING_FOLD } StringCase;

Text string_text(const String *string);
void string_retain(String *string);
void string_release(String *string);
bool string_builder_append(StringBuilder *builder, Text part);
Value string_builder_finish(StringBuilder *builder);
void string_builder_destroy(StringBuilder *builder);
const char *string_index(Value string, Value index, const Value *fallback, Value *result, bool *allocation_failed);
const char *string_count(Value string, Value *result);
const char *string_length(Text text, int64_t *result);
const char *string_change_case(Value string, StringCase map, Value *result);
const char *string_equals(Value left, Value right, bool ignore_case, bool *equal);

#endif
