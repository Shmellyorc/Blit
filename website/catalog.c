// Link against the same libraries as the SDK so optional features and
// non-contiguous library ranges follow the compiler's name lookup.
#include "bytecode.h"
#include <string.h>

static bool exported[NATIVE_COUNT];

static void parameters(const ParameterInfo *values, uint32_t count, uint32_t required, NativeId id)
{
    if (count == NO_INDEX) printf("\t...");
    else for (size_t i = 0; i < count; i++) {
        const ParameterInfo *p = values + i;
        const char *type = native_draw_source_argument(id, (uint32_t)i) ? "image or canvas or animator" : type_name(p->type);
        printf("\t%s%s : %s", i >= required ? "?" : "", p->name.data, type);
        if (p->element) printf("[%s]", type_name(p->element));
        if (p->alternate) printf(" or %s", type_name(p->alternate));
    }
    puts("");
}

static void signature(const char *module, const char *name, const Native *fn, const char *kind)
{
    NativeId id = fn == &native_dict_add ? NATIVE_COUNT : (NativeId)(fn - natives);
    if (id != NATIVE_COUNT) exported[id] = true;
    printf("%s\t%s\t%s\t%s", module, name, kind, type_name(fn->result));
    // The compiler specializes the array returned by scene.list.
    if (id == NATIVE_SCENE_LIST) printf("[%s]", type_name(TYPE_STRING));
    parameters(fn->parameters, fn->parameter_count, fn->minimum_arguments, id);
    const Native *coordinate = native_coordinate_signature(id);
    if (coordinate) {
        printf("%s\t%s\t%s\t%s", module, name, kind, type_name(coordinate->result));
        parameters(coordinate->parameters, coordinate->parameter_count, coordinate->minimum_arguments, id);
    }
}

int main(void)
{
    for (size_t i = 0; native_builtin_at(i) != NATIVE_COUNT; ++i) {
        NativeId id = native_builtin_at(i);
        signature("core", natives[id].name.data, &natives[id], "function");
    }
    signature("core", native_dict_add.name.data, &native_dict_add, "function");
    for (Type type = TYPE_ANY; type < TYPE_BUILTIN_COUNT; ++type) {
        for (size_t i = 0;; ++i) {
            const NativeConstant *member = native_static_constant_at(type, i);
            if (!member) break;
            printf("%s\t%s\tconstant\t%s\n", type_name(type), member->name.data, member->description);
        }
        for (size_t i = 0;; ++i) {
            NativeId id = native_static_method_at(type, i);
            if (id == NATIVE_COUNT) break;
            signature(type_name(type), natives[id].name.data, &natives[id], "static");
        }
    }
    size_t count;
    const NativeLibrary *libraries = native_libraries(&count);
    for (size_t i = 0; i < count; ++i) {
        const NativeLibrary *lib = libraries + i;
        for (size_t j = 0;; ++j) {
            NativeLibraryFunction function = native_library_function_at(lib, j);
            if (function.id == NATIVE_COUNT) break;
            signature(lib->name.data, function.name.data, &natives[function.id], "function");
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
            if (id != NATIVE_COUNT) signature(type_name(t), natives[id].name.data, &natives[id], "method");
            else if (m.type == TYPE_FN) {
                printf("%s\t%s\tmethod\t%s", type_name(t), m.name.data, type_name(m.call_result));
                parameters(m.parameters, m.parameter_count, m.minimum_arguments, NATIVE_COUNT);
            } else printf("%s\t%s\tfield\t%s\n", type_name(t), m.name.data, type_name(m.type));
        }
    }
    for (NativeId id = NATIVE_ENUM_NAMES; id <= NATIVE_ENUM_CONTAINS; ++id)
        signature("enum", natives[id].name.data, &natives[id], "method");
    for (size_t i = 0; i < NATIVE_COUNT; ++i) {
        // The compiled image format reserves retired IDs.
        if (!natives[i].name.length) continue;
        if (i == NATIVE_V3_WINDOW_CREATE || i == NATIVE_V3_WINDOW_SET_VIEWPORT ||
            i == NATIVE_LEGACY_FONT_CREATE || i == NATIVE_LEGACY_FONT_FROM_IMAGE ||
            i == NATIVE_LEGACY_DRAW_TEXT || i == NATIVE_LEGACY_FONT_MEASURE) continue;
        if (!exported[i]) {
            fprintf(stderr, "Unclassified native ID %zu\n", i);
            return 1;
        }
    }
    return 0;
}
