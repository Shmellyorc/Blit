#include "value_display.h"
#include "bytecode.h"

enum { DISPLAY_DEPTH = 8, DISPLAY_ENTRIES = 32, DISPLAY_VALUES = 128, DISPLAY_STRING = 128 };

typedef struct {
    Heap *heap;
    bool (*write)(void *output, Text text);
    void *output;
    size_t remaining;
    ObjectHandle parents[DISPLAY_DEPTH];
} Display;

static bool emit(Display *display, Text text)
{
    return text.data && (!text.length || display->write(display->output, text));
}

static bool literal(Display *display, const char *text)
{
    return emit(display, text_from_cstr(text));
}

static bool quoted(Display *display, Text text)
{
    if (!literal(display, "\"")) {
        return false;
    }
    size_t i = 0, start = 0;
    while (i < text.length && i < DISPLAY_STRING) {
        unsigned char byte = (unsigned char)text.data[i];
        size_t width = utf8_width(text.data + i, text.length - i);
        if (width > DISPLAY_STRING - i) {
            break;
        }
        const char *escape;
        switch (byte) {
        case '"': escape = "\\\""; break;
        case '\\': escape = "\\\\"; break;
        case '\n': escape = "\\n"; break;
        case '\r': escape = "\\r"; break;
        case '\t': escape = "\\t"; break;
        default: escape = NULL; break;
        }
        char hex[5];
        if (!escape && (!width || byte < 0x20 || byte == 0x7f)) {
            snprintf(hex, sizeof hex, "\\x%02x", (unsigned)byte);
            escape = hex;
        }
        if (escape) {
            if (!emit(display, (Text){text.data + start, i - start}) || !literal(display, escape)) {
                return false;
            }
            start = ++i;
        } else {
            i += width;
        }
    }
    return emit(display, (Text){text.data + start, i - start}) &&
           (i == text.length || literal(display, "...")) && literal(display, "\"");
}

static bool bare_key(Text text)
{
    if (!text.length || text.length > DISPLAY_STRING || text_equal(text, text_from_cstr("nil")) ||
        text_equal(text, text_from_cstr("true")) || text_equal(text, text_from_cstr("false"))) {
        return false;
    }
    for (size_t i = 0; i < text.length; ++i) {
        char c = text.data[i];
        if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (i && c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

static bool identifier(Display *display, Text name, bool nested)
{
    if (nested && name.length > DISPLAY_STRING) {
        return emit(display, (Text){name.data, DISPLAY_STRING}) && literal(display, "...");
    }
    return emit(display, name);
}

static bool enum_name(Display *display, Value value, bool nested)
{
    Type type = value.as.enumeration.type;
    int64_t number = value.as.enumeration.integer;
    const NativeEnum *native = native_enum(type);
    if (native && number >= 0 && (uint64_t)number < native->count && native->names[number].length) {
        size_t count;
        const NativeLibrary *libraries = native_libraries(&count);
        for (size_t i = 0; i < count; ++i) {
            if (libraries[i].first == native->start) {
                return emit(display, libraries[i].name) && literal(display, ".") &&
                       emit(display, native->group) && literal(display, ".") &&
                       emit(display, native->names[number]);
            }
        }
    }
    if (!identifier(display, text_from_cstr(types_name(&display->heap->types, type)), nested)) {
        return false;
    }
    Text name = types_enum_member_name(&display->heap->types, type, number);
    if (name.length) {
        return literal(display, ".") && identifier(display, name, nested);
    }
    char buffer[VALUE_FORMAT_CAPACITY];
    return literal(display, "(") && emit(display, value_format(value, buffer)) && literal(display, ")");
}

static bool format(Display *display, Value value, size_t depth, bool key);

static bool collection(Display *display, Value value, size_t depth)
{
    ObjectHandle handle = value.as.object.handle;
    for (size_t i = 0; i < depth; ++i) {
        if (object_handle_equal(handle, display->parents[i])) {
            return literal(display, "<cycle>");
        }
    }
    bool dict = value.kind == VALUE_DICT;
    size_t count;
    if (heap_count(display->heap, value, &count) != HEAP_OK || !literal(display, dict ? "{" : "[")) {
        return false;
    }
    size_t shown = 0;
    if (depth < DISPLAY_DEPTH) {
        display->parents[depth] = handle;
        size_t needed = dict ? 2 : 1;
        for (; shown < count && shown < DISPLAY_ENTRIES && display->remaining >= needed; ++shown) {
            HeapEntry entry;
            if (!heap_inspect_entry(display->heap, value, shown, &entry) ||
                (shown && !literal(display, ", ")) ||
                (dict && (!format(display, entry.key, depth + 1, true) || !literal(display, ": "))) ||
                !format(display, entry.value, depth + 1, false)) {
                return false;
            }
        }
    }
    return (shown == count || literal(display, shown ? ", ..." : "...")) &&
           literal(display, dict ? "}" : "]");
}

static bool format(Display *display, Value value, size_t depth, bool key)
{
    --display->remaining;
    if (value_is_managed(value) && !heap_reference_live(display->heap, value)) {
        return literal(display, "<freed allocation>");
    }
    if (value.kind == VALUE_ARRAY || value.kind == VALUE_DICT) {
        return collection(display, value, depth);
    }
    if (value.kind == VALUE_ENUM) {
        return enum_name(display, value, depth != 0);
    }
    if (depth && value_type(value) == TYPE_STRING) {
        Text text = value_string_text(value);
        return key && bare_key(text) ? emit(display, text) : quoted(display, text);
    }
    char buffer[VALUE_FORMAT_CAPACITY];
    return emit(display, value_format(value, buffer));
}

static bool append_text(void *output, Text text)
{
    return string_builder_append(output, text);
}

static bool write_text(void *output, Text text)
{
    return fwrite(text.data, 1, text.length, output) == text.length;
}

bool value_display_append(Heap *heap, StringBuilder *output, Value value)
{
    Display display = {.heap = heap, .write = append_text, .output = output, .remaining = DISPLAY_VALUES};
    return format(&display, value, 0, false);
}

bool value_display_write(Heap *heap, FILE *output, Value value)
{
    Display display = {.heap = heap, .write = write_text, .output = output, .remaining = DISPLAY_VALUES};
    return format(&display, value, 0, false);
}
