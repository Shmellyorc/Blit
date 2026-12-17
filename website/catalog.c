// Link against the same libraries as the SDK so optional features and
// non-contiguous library ranges follow the compiler's name lookup.
#include "bytecode.h"
#include <string.h>

static bool exported[NATIVE_COUNT];

static void signature(const char *module, const Native *fn, const char *kind)
{
    if (fn != &native_dict_add) exported[fn - natives] = true;
    printf("%s\t%s\t%s\t%s", module, fn->name.data, kind, type_name(fn->result));
    if (fn->parameter_count == NO_INDEX) printf("\t...");
    else for (size_t i = 0; i < fn->parameter_count; i++) {
        const ParameterInfo *p = fn->parameters + i;
        printf("\t%s%s : %s", i >= fn->minimum_arguments ? "?" : "", p->name.data, type_name(p->type));
    }
    puts("");
}

int main(void)
{
    for (size_t i = 0; native_builtin_at(i) != NATIVE_COUNT; ++i) {
        NativeId id = native_builtin_at(i);
        signature("core", &natives[id], "function");
    }
    signature("core", &native_dict_add, "function");
    signature("color", &natives[NATIVE_COLOR_FROM_HSV], "method");
    size_t count;
    const NativeLibrary *libraries = native_libraries(&count);
    for (size_t i = 0; i < count; ++i) {
        const NativeLibrary *lib = libraries + i;
        for (size_t j = 0;; ++j) {
            NativeId id = native_library_function_at(lib, j);
            if (id == NATIVE_COUNT) break;
            signature(lib->name.data, &natives[id], "function");
        }
        size_t groups;
        const NativeConstantGroup *constants = native_constant_groups(lib, &groups);
        for (size_t j = 0; j < groups; ++j) {
            const NativeConstantGroup *group = constants + j;
            for (size_t k = 0; k < group->count; ++k) {
                const NativeConstant *member = group->members + k;
                if (group->name.length) {
                    printf("%s\t%s.%s\tconstant\t%s\n", lib->name.data, group->name.data,
                           member->name.data, type_name(value_type(member->value)));
                } else {
                    printf("%s\t%s\tconstant\t%.17g\n", lib->name.data, member->name.data, member->value.as.decimal);
                }
            }
        }
    }
    const NativeEnum *enums = native_enums(&count);
    for (size_t i = 0; i < count; ++i) {
        const NativeEnum *e = enums + i;
        const char *lib = native_enum_library(e)->name.data;
        for (size_t j = 0; j < e->count; ++j)
            if (e->names[j].length)
                printf("%s\t%s.%s\tenum\t%zu\n", lib, e->group.data, e->names[j].data, j);
        int64_t value;
        if (e->type == TYPE_WINDOW_SCALE && native_enum_member_value(e, text_from_cstr("COVER"), &value))
            printf("%s\t%s.COVER\tenum\t%lld\n", lib, e->group.data, (long long)value);
    }
    for (Type t = TYPE_ANY; t < TYPE_BUILTIN_COUNT; ++t) {
        if (native_enum(t)) continue;
        for (size_t i = 0;; ++i) {
            NativeMember m = native_member_at(t, i);
            if (!m.name.length) break;
            NativeId id = native_method(t, m.name);
            if (t == TYPE_RANDOM_GENERATOR) id = NATIVE_RANDOM_SEED + i;
            if (id != NATIVE_COUNT) signature(type_name(t), &natives[id], "method");
            else if (t == TYPE_VEC2 && m.type == TYPE_FN)
                printf("vec2\t%s\tmethod\t%s%s\n", m.name.data, type_name(m.call_result),
                       !strcmp(m.name.data, "dot") ? "\tother : vec2" :
                       !strcmp(m.name.data, "rotated") ? "\tangle : number" : "");
            else if (t == TYPE_SIGNAL)
                printf("signal\t%s\tmethod\tvoid\t%s\n", m.name.data, i == SIGNAL_EMIT ? "..." : "callback : fn");
            else printf("%s\t%s\tfield\t%s\n", type_name(t), m.name.data, type_name(m.type));
        }
    }
    for (NativeId id = NATIVE_ENUM_NAMES; id <= NATIVE_ENUM_CONTAINS; ++id)
        signature("enum", &natives[id], "method");
    for (size_t i = 0; i < NATIVE_COUNT; ++i) {
        // Compatibility slots are available only to compiled images.
        if (i == NATIVE_V3_WINDOW_CREATE || i == NATIVE_V3_WINDOW_SET_VIEWPORT ||
            i == NATIVE_V3_UI_LABEL || i == NATIVE_V3_UI_SET_TEXT ||
            i == NATIVE_LEGACY_FONT_CREATE || i == NATIVE_LEGACY_FONT_FROM_IMAGE) continue;
        if (!exported[i]) {
            fprintf(stderr, "Unclassified native ID %zu\n", i);
            return 1;
        }
    }
    return 0;
}
