#include "publish_manifest.h"
#include "archive.h"
#include "paths.h"
#include "platform.h"
#include "project_manifest.h"
#include "semver.h"
#include "wire.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { MANIFEST_LIMIT = 1024 * 1024, PATH_COUNT_LIMIT = 512, DEPENDENCY_LIMIT = 64, PROFILE_LIMIT = 128 };

static const char *const target_names[] = {
    [PUBLISH_LINUX_X64] = "linux-x64",
    [PUBLISH_LINUX_ARM64] = "linux-arm64",
    [PUBLISH_WINDOWS_X64] = "windows-x64",
    [PUBLISH_WINDOWS_ARM64] = "windows-arm64",
    [PUBLISH_MACOS_UNIVERSAL] = "macos-universal",
    [PUBLISH_WEB_WASM32] = "web-wasm32",
    [PUBLISH_WEB_WASM64] = "web-wasm64",
};

const char *publish_target_name(PublishTarget target)
{
    return target < PUBLISH_TARGET_COUNT ? target_names[target] : NULL;
}

PublishTarget publish_target_parse(Text name)
{
    for (PublishTarget i = 0; i < PUBLISH_TARGET_COUNT; ++i) {
        if (text_equal(name, text_from_cstr(target_names[i]))) {
            return i;
        }
    }
    return PUBLISH_TARGET_COUNT;
}

PublishTarget publish_host_target(void)
{
    HostArchitecture arch = platform_architecture();
    if (arch != ARCH_X64 && arch != ARCH_ARM64) {
        return PUBLISH_TARGET_COUNT;
    }
    switch (platform_id()) {
    case HOST_LINUX: return arch == ARCH_X64 ? PUBLISH_LINUX_X64 : PUBLISH_LINUX_ARM64;
    case HOST_WINDOWS: return arch == ARCH_X64 ? PUBLISH_WINDOWS_X64 : PUBLISH_WINDOWS_ARM64;
    case HOST_MACOS: return PUBLISH_MACOS_UNIVERSAL;
    default: return PUBLISH_TARGET_COUNT;
    }
}

HostPlatform publish_target_platform(PublishTarget target)
{
    switch (target) {
    case PUBLISH_LINUX_X64: case PUBLISH_LINUX_ARM64: return HOST_LINUX;
    case PUBLISH_WINDOWS_X64: case PUBLISH_WINDOWS_ARM64: return HOST_WINDOWS;
    case PUBLISH_MACOS_UNIVERSAL: return HOST_MACOS;
    case PUBLISH_WEB_WASM32: case PUBLISH_WEB_WASM64: return HOST_WEB;
    default: return HOST_UNKNOWN;
    }
}

static bool lower_letter(char code)
{
    return code >= 'a' && code <= 'z';
}

static bool digit(char code)
{
    return code >= '0' && code <= '9';
}

static bool id_part(char code)
{
    return lower_letter(code) || digit(code);
}

bool publish_id_valid(Text id)
{
    if (!id.length || id.length > 96) {
        return false;
    }
    bool needs_label = true, dot = false;
    for (size_t i = 0; i < id.length; ++i) {
        char code = id.data[i];
        if (needs_label && !id_part(code)) {
            return false;
        }
        if (code == '.') {
            if (id.data[i - 1] == '-') {
                return false;
            }
            needs_label = true;
            dot = true;
        } else if (id_part(code) || code == '-') {
            needs_label = false;
        } else {
            return false;
        }
    }
    return dot && !needs_label && id.data[id.length - 1] != '-';
}

void publish_default_id(Text name, char id[96])
{
    static const char prefix[] = "com.blit.";
    memcpy(id, prefix, sizeof prefix - 1);
    size_t length = sizeof prefix - 1;
    bool separator = false;
    for (size_t i = 0; i < name.length && length + 2 < 96; ++i) {
        char code = name.data[i];
        if (code >= 'A' && code <= 'Z') {
            code = (char)(code - 'A' + 'a');
        }
        if (id_part(code)) {
            if (separator) {
                id[length++] = '-';
                separator = false;
            }
            id[length++] = code;
        } else {
            separator = length > sizeof prefix - 1;
        }
    }
    if (length == sizeof prefix - 1) {
        memcpy(id + length, "game", 4);
        length += 4;
    }
    id[length] = '\0';
}

typedef struct {
    const char *name;
    ValueKind kind;
} ManifestField;

static bool invalid(const PublishManifest *manifest, Diagnostic *diag, const char *field, const char *reason)
{
    diagnostic_set(diag, &manifest->source, (Span){0}, "BL4101", "publishing field '%s' %s", field, reason);
    return false;
}

static ValueKind schema_kind(Value value)
{
    return value.kind == VALUE_DYNAMIC_STRING ? VALUE_STRING : value.kind;
}

static bool validate_object(PublishManifest *manifest, Value object, const char *parent,
                            const ManifestField *fields, size_t field_count, Diagnostic *diag)
{
    if (object.kind != VALUE_DICT) {
        return invalid(manifest, diag, parent, "must be an object");
    }
    size_t length = wire_count(&manifest->heap, object);
    for (size_t i = 0; i < length; ++i) {
        HeapEntry property;
        if (heap_entry(&manifest->heap, object, i, &property) != HEAP_OK) {
            return invalid(manifest, diag, parent, "could not be read");
        }
        Text key = wire_text(property.key);
        size_t field = 0;
        while (field < field_count && !text_equal(key, text_from_cstr(fields[field].name))) {
            ++field;
        }
        if (field == field_count) {
            diagnostic_set(diag, &manifest->source, (Span){0}, "BL4101",
                           "unknown publishing field '%.*s' in %s", (int)key.length, key.data, parent);
            return false;
        }
        ValueKind kind = schema_kind(property.value);
        if (kind != fields[field].kind && !(kind == VALUE_DICT && strcmp(fields[field].name, "targets") == 0)) {
            return invalid(manifest, diag, fields[field].name, "has the wrong JSON type");
        }
    }
    return true;
}

#define VALID_OBJECT(m, value, parent, fields, diag) \
    validate_object((m), (value), (parent), (fields), sizeof (fields) / sizeof *(fields), (diag))

static bool safe_text(Text text, size_t min, size_t max)
{
    return text.length >= min && text.length <= max &&
           (!text.length || !memchr(text.data, '\0', text.length));
}

static bool script_path(Text text)
{
    return archive_path_valid(text) && text.length > 3 &&
           memcmp(text.data + text.length - 3, ".bl", 3) == 0;
}

static bool package_path(Text text)
{
    return archive_path_valid(text) && !memchr(text.data, '*', text.length) &&
           !memchr(text.data, '?', text.length);
}

static bool glob_valid(Text text)
{
    if (!archive_path_valid(text)) {
        return false;
    }
    for (size_t i = 1; i < text.length; ++i) {
        if (text.data[i - 1] == '*' && text.data[i] == '*' &&
            ((i > 1 && text.data[i - 2] != '/') ||
             (i + 1 < text.length && text.data[i + 1] != '/'))) {
            return false;
        }
    }
    return true;
}

static bool read_paths(PublishManifest *manifest, Value value, bool scripts, const char *field,
                        PublishPaths *paths, Diagnostic *diag)
{
    if (value.kind == VALUE_NIL) {
        return true;
    }
    size_t count = wire_count(&manifest->heap, value);
    if (count > PATH_COUNT_LIMIT) {
        return invalid(manifest, diag, field, "contains too many paths");
    }
    Text *entries = count ? arena_alloc(&manifest->arena, count * sizeof *entries) : NULL;
    if (count && !entries) {
        return invalid(manifest, diag, field, "could not be allocated");
    }
    for (size_t i = 0; i < count; ++i) {
        Text path = wire_text(wire_at(&manifest->heap, value, i));
        if (scripts ? !script_path(path) || !package_path(path) : !glob_valid(path)) {
            return invalid(manifest, diag, field, scripts ? "must contain relative .bl paths" :
                           "must contain relative glob patterns, with ** as a full segment");
        }
        entries[i] = path;
    }
    *paths = (PublishPaths){entries, count};
    return true;
}

static Text string_option(Heap *heap, Value object, const char *key, Text fallback)
{
    Value value = wire_get(heap, object, key);
    return value.kind == VALUE_NIL ? fallback : wire_text(value);
}

static bool bool_option(Heap *heap, Value object, const char *key, bool fallback)
{
    Value value = wire_get(heap, object, key);
    return value.kind == VALUE_NIL ? fallback : value.as.boolean;
}

static bool read_settings(PublishManifest *m, Value object, bool xpack, PublishSettings *settings, Diagnostic *diag)
{
    static const ManifestField asset_fields[] = {{"include", VALUE_ARRAY}, {"exclude", VALUE_ARRAY}};
    static const ManifestField package_fields[] = {
        {"embedded", VALUE_BOOL}, {"compression", VALUE_BOOL}, {"encryption", VALUE_BOOL},
    };
    static const ManifestField pack_options[] = {{"compression", VALUE_BOOL}, {"encryption", VALUE_BOOL}};
    Heap *heap = &m->heap;
    Value assets = wire_get(heap, object, "assets"), package = wire_get(heap, object, "package");
    if ((assets.kind != VALUE_NIL && !VALID_OBJECT(m, assets, "assets", asset_fields, diag)) ||
        (package.kind != VALUE_NIL && (xpack ? !VALID_OBJECT(m, package, "package", pack_options, diag) :
                                      !VALID_OBJECT(m, package, "package", package_fields, diag)))) {
        return false;
    }
    settings->entry = string_option(heap, object, "entry", settings->entry);
    if ((!xpack || settings->entry.length || wire_get(heap, object, "entry").kind != VALUE_NIL) &&
        (!script_path(settings->entry) || !package_path(settings->entry))) {
        return invalid(m, diag, "entry", "must name a relative .bl file");
    }
    Text mode = string_option(heap, object, "mode", settings->debug ? text_from_cstr("debug") : text_from_cstr("release"));
    settings->debug = text_equal(mode, text_from_cstr("debug"));
    if (!settings->debug && !text_equal(mode, text_from_cstr("release"))) {
        return invalid(m, diag, "mode", "must be debug or release");
    }
    settings->embedded = bool_option(heap, package, "embedded", settings->embedded);
    settings->compression = bool_option(heap, package, "compression", settings->compression);
    settings->encryption = bool_option(heap, package, "encryption", settings->encryption);
    Value include = wire_get(heap, assets, "include");
    settings->has_includes |= include.kind != VALUE_NIL;
    return read_paths(m, include, false, "assets.include", &settings->includes, diag) &&
           read_paths(m, wire_get(heap, assets, "exclude"), false, "assets.exclude", &settings->excludes, diag) &&
           read_paths(m, wire_get(heap, object, "scripts"), true, "scripts", &settings->scripts, diag);
}

static bool profile_name_valid(Text name)
{
    if (!name.length || name.length > 64 || !id_part(name.data[0])) {
        return false;
    }
    for (size_t i = 1; i < name.length; ++i) {
        char code = name.data[i];
        if (!id_part(code) && code != '-' && code != '_') {
            return false;
        }
    }
    return true;
}

static const struct {
    const char *name;
    uint32_t mib[2];
} memory_modes[PUBLISH_MEMORY_COUNT] = {
#define BLIT_WEB_MEMORY(id, name, wasm32, wasm64) [PUBLISH_MEMORY_##id] = {#name, {wasm32, wasm64}},
#include "publish_memory.def"
#undef BLIT_WEB_MEMORY
};

const char *publish_memory_name(PublishMemory memory)
{
    return memory_modes[memory].name;
}

uint32_t publish_memory_pages(PublishTarget target, PublishMemory memory)
{
    return memory_modes[memory].mib[target == PUBLISH_WEB_WASM64] * 16;
}

PublishMemory publish_memory_variant(PublishTarget target, PublishMemory memory)
{
    uint32_t pages = publish_memory_pages(target, memory);
    for (PublishMemory mode = PUBLISH_MEMORY_NORMAL; mode < memory; ++mode) {
        if (publish_memory_pages(target, mode) == pages) {
            return mode;
        }
    }
    return memory;
}

static PublishMemory parse_memory_mode(Text name)
{
    for (PublishMemory mode = PUBLISH_MEMORY_NORMAL; mode < PUBLISH_MEMORY_COUNT; ++mode) {
        if (text_equal(name, text_from_cstr(publish_memory_name(mode)))) {
            return mode;
        }
    }
    return PUBLISH_MEMORY_COUNT;
}

static bool read_profiles(PublishManifest *m, Value object, Diagnostic *diag)
{
    static const ManifestField fields[] = {
        {"target", VALUE_STRING}, {"tags", VALUE_ARRAY}, {"entry", VALUE_STRING}, {"mode", VALUE_STRING},
        {"assets", VALUE_DICT}, {"package", VALUE_DICT}, {"scripts", VALUE_ARRAY}, {"memory", VALUE_STRING},
    };
    Heap *heap = &m->heap;
    size_t count = wire_count(heap, object);
    if (count > PROFILE_LIMIT) {
        return invalid(m, diag, "targets", "contains too many profiles");
    }
    if (!count) {
        return true;
    }
    PublishProfile *profiles = arena_alloc(&m->arena, count * sizeof *profiles);
    if (!profiles) {
        return invalid(m, diag, "targets", "could not allocate profiles");
    }
    for (size_t i = 0; i < count; ++i) {
        HeapEntry entry;
        if (heap_entry(heap, object, i, &entry) != HEAP_OK) {
            return invalid(m, diag, "targets", "could not read a profile");
        }
        Text name = wire_text(entry.key);
        if (!profile_name_valid(name)) {
            return invalid(m, diag, "targets", "profile names require lowercase letters, digits, hyphens or underscores");
        }
        char field[80];
        snprintf(field, sizeof field, "targets.%.*s", (int)name.length, name.data);
        if (!VALID_OBJECT(m, entry.value, field, fields, diag)) {
            return false;
        }
        PublishTarget target = publish_target_parse(wire_text(wire_get(heap, entry.value, "target")));
        if (target == PUBLISH_TARGET_COUNT) {
            return invalid(m, diag, field, "must specify a supported publishing target");
        }
        PublishProfile *profile = &profiles[i];
        *profile = (PublishProfile){.name = name, .target = target, .settings = m->settings};
        Value memory = wire_get(heap, entry.value, "memory");
        if (memory.kind != VALUE_NIL) {
            char memory_field[sizeof field + sizeof ".memory"];
            snprintf(memory_field, sizeof memory_field, "%s.memory", field);
            if (publish_target_platform(target) != HOST_WEB) {
                return invalid(m, diag, memory_field, "is only supported for browser targets");
            }
            profile->settings.memory = parse_memory_mode(wire_text(memory));
            if (profile->settings.memory == PUBLISH_MEMORY_COUNT) {
                return invalid(m, diag, memory_field, "must be low, normal, high or maximum");
            }
        }
        const char *error = feature_tags_read(heap, &m->arena, wire_get(heap, entry.value, "tags"),
                                              publish_target_platform(target), false, &profile->tags);
        if (error) {
            return invalid(m, diag, field, error);
        }
        if (!read_settings(m, entry.value, false, &profile->settings, diag)) {
            return false;
        }
    }
    m->profiles = profiles;
    m->profile_count = count;
    return true;
}

static bool read_targets(PublishManifest *manifest, Value value, Diagnostic *diag)
{
    if (value.kind == VALUE_NIL) {
        return true;
    }
    if (value.kind == VALUE_DICT) {
        return read_profiles(manifest, value, diag);
    }
    size_t count = wire_count(&manifest->heap, value);
    if (!count || count > PUBLISH_TARGET_COUNT) {
        return invalid(manifest, diag, "targets", "must select one or more distinct targets");
    }
    for (size_t i = 0; i < count; ++i) {
        PublishTarget target = publish_target_parse(wire_text(wire_at(&manifest->heap, value, i)));
        if (target == PUBLISH_TARGET_COUNT || (manifest->targets & (1u << target))) {
            return invalid(manifest, diag, "targets", "contains an unknown or duplicate target");
        }
        manifest->targets |= 1u << target;
    }
    return true;
}

static bool read_dependencies(PublishManifest *m, Value input, Diagnostic *diag)
{
    if (input.kind == VALUE_NIL) {
        return true;
    }
    size_t count = wire_count(&m->heap, input);
    if (count > DEPENDENCY_LIMIT) {
        return invalid(m, diag, "dependencies", "has too many entries");
    }
    PackDependency *deps = count ? arena_alloc(&m->arena, count * sizeof *deps) : NULL;
    if (count && !deps) {
        return invalid(m, diag, "dependencies", "could not be allocated");
    }
    for (size_t i = 0; i < count; ++i) {
        HeapEntry property;
        if (heap_entry(&m->heap, input, i, &property) != HEAP_OK) {
            return invalid(m, diag, "dependencies", "could not be read");
        }
        Text id = wire_text(property.key), range = wire_text(property.value);
        bool unused;
        if (!publish_id_valid(id) || text_equal(id, m->id) || !semver_range(range, NULL, &unused)) {
            return invalid(m, diag, "dependencies", "must map other XPack IDs to valid version ranges");
        }
        deps[i] = (PackDependency){id, range};
    }
    m->dependencies = deps;
    m->dependency_count = count;
    return true;
}

static bool read_pack_fields(PublishManifest *m, Value object, Diagnostic *diag)
{
    Heap *heap = &m->heap;
    if (wire_get(heap, object, "name").kind == VALUE_NIL ||
        wire_get(heap, object, "id").kind == VALUE_NIL ||
        wire_get(heap, object, "version").kind == VALUE_NIL) {
        return invalid(m, diag, "name/id/version", "must be supplied for an XPack");
    }
    m->game = wire_text(wire_get(heap, object, "game"));
    if (!publish_id_valid(m->game)) {
        return invalid(m, diag, "game", "must name the game's lowercase dotted ID");
    }
    bool unused;
    m->game_version = string_option(heap, object, "game_version", text_from_cstr("*"));
    if (!semver_range(m->game_version, NULL, &unused)) {
        return invalid(m, diag, "game_version", "must be a valid version range");
    }
    char *mount = arena_alloc(&m->arena, sizeof "xpacks/" + m->id.length);
    if (!mount) {
        return invalid(m, diag, "mount", "could not be allocated");
    }
    snprintf(mount, sizeof "xpacks/" + m->id.length, "xpacks/%.*s", (int)m->id.length, m->id.data);
    m->mount = string_option(heap, object, "mount", text_from_cstr(mount));
    if ((!package_path(m->mount) || m->mount.data[0] == '.') &&
        !text_equal(m->mount, text_from_cstr("."))) {
        return invalid(m, diag, "mount", "must stay inside the project or be '.' for an explicit root overlay");
    }
    return read_dependencies(m, wire_get(heap, object, "dependencies"), diag);
}

static bool read_manifest(PublishManifest *m, Value object, bool xpack, Diagnostic *diag)
{
    static const ManifestField main_fields[] = {
        {"name", VALUE_STRING}, {"id", VALUE_STRING}, {"version", VALUE_STRING}, {"author", VALUE_STRING},
        {"description", VALUE_STRING}, {"icon", VALUE_STRING}, {"entry", VALUE_STRING}, {"output", VALUE_STRING},
        {"mode", VALUE_STRING}, {"targets", VALUE_ARRAY}, {"assets", VALUE_DICT}, {"package", VALUE_DICT},
        {"windows", VALUE_DICT}, {"macos", VALUE_DICT}, {"scripts", VALUE_ARRAY},
        {"$schema", VALUE_STRING}, {"ui", VALUE_DICT},
    };
    static const ManifestField pack_fields[] = {
        {"name", VALUE_STRING}, {"id", VALUE_STRING}, {"version", VALUE_STRING}, {"author", VALUE_STRING},
        {"description", VALUE_STRING}, {"entry", VALUE_STRING}, {"output", VALUE_STRING},
        {"mode", VALUE_STRING}, {"assets", VALUE_DICT}, {"package", VALUE_DICT}, {"scripts", VALUE_ARRAY},
        {"game", VALUE_STRING}, {"game_version", VALUE_STRING}, {"mount", VALUE_STRING},
        {"dependencies", VALUE_DICT},
    };
    static const ManifestField windows_fields[] = {{"console", VALUE_BOOL}};
    static const ManifestField mac_fields[] = {{"category", VALUE_STRING}};
    if (xpack ? !VALID_OBJECT(m, object, "xpack.json", pack_fields, diag) :
                !VALID_OBJECT(m, object, "project manifest", main_fields, diag)) {
        return false;
    }
    Heap *heap = &m->heap;
    Value windows = wire_get(heap, object, "windows"), macos = wire_get(heap, object, "macos");
    if ((windows.kind != VALUE_NIL && !VALID_OBJECT(m, windows, "windows", windows_fields, diag)) ||
        (macos.kind != VALUE_NIL && !VALID_OBJECT(m, macos, "macos", mac_fields, diag))) {
        return false;
    }
    m->name = string_option(heap, object, "name", m->name);
    publish_default_id(m->name, m->fallback_id);
    m->id = string_option(heap, object, "id", text_from_cstr(m->fallback_id));
    m->version = string_option(heap, object, "version", m->version);
    m->author = string_option(heap, object, "author", (Text){0});
    m->description = string_option(heap, object, "description", (Text){0});
    m->settings.output = string_option(heap, object, "output", m->settings.output);
    m->icon = string_option(heap, object, "icon", (Text){0});
    m->category = string_option(heap, macos, "category", m->category);
    m->console = bool_option(heap, windows, "console", false);
    Semver version;
    if (!safe_text(m->name, 1, 180) || !safe_text(m->author, 0, 256) ||
        !safe_text(m->description, 0, 4096)) {
        return invalid(m, diag, "name/author/description", "contains invalid or oversized text");
    }
    if (!publish_id_valid(m->id)) {
        return invalid(m, diag, "id", "must be a lowercase dotted identifier");
    }
    if (!semver_parse(m->version, &version)) {
        return invalid(m, diag, "version", "must be a semantic version");
    }
    if (!package_path(m->settings.output) || m->settings.output.data[0] == '.') {
        return invalid(m, diag, "output", "must name an ordinary relative directory inside the project");
    }
    if (wire_get(heap, object, "icon").kind != VALUE_NIL && !package_path(m->icon)) {
        return invalid(m, diag, "icon", "must name a relative icon file");
    }
    if (!safe_text(m->category, 1, 80)) {
        return invalid(m, diag, "macos.category", "must name a category");
    }
    for (size_t i = 0; i < m->category.length; ++i) {
        char code = m->category.data[i];
        if (!id_part(code) && code != '.' && code != '-') {
            return invalid(m, diag, "macos.category", "must use lowercase letters, digits, dots or hyphens");
        }
    }
    return read_settings(m, object, xpack, &m->settings, diag) &&
           (xpack ? read_pack_fields(m, object, diag) : read_targets(m, wire_get(heap, object, "targets"), diag));
}

static void manifest_defaults(PublishManifest *m, const char *path, Text default_name, bool xpack)
{
    if (!safe_text(default_name, 1, 180)) {
        default_name = text_from_cstr("Blit Game");
    }
    m->source.path = path;
    m->name = default_name;
    publish_default_id(default_name, m->fallback_id);
    m->id = text_from_cstr(m->fallback_id);
    m->version = text_from_cstr("1.0.0");
    m->settings.entry = xpack ? (Text){0} : text_from_cstr("main.bl");
    m->settings.output = text_from_cstr("build");
    m->category = text_from_cstr("games");
    m->settings.embedded = true;
    m->settings.compression = true;
}

bool publish_manifest_load(PublishManifest *m, const char *path, Text default_name, bool xpack, Diagnostic *diag)
{
    manifest_defaults(m, path, default_name, xpack);
    FileStream input;
    int error = file_open(path, FILE_MODE_READ, &input);
    if (error == ENOENT) {
        return (!xpack && !project_manifest_canonical(path)) || invalid(m, diag, path, "does not exist");
    }
    FileBytes bytes = {0};
    if (!error) {
        error = file_read(&input, MANIFEST_LIMIT, true, &bytes);
        int close_error = file_close(&input);
        if (!error) {
            error = close_error;
        }
    }
    if (error) {
        free(bytes.data);
        diagnostic_set(diag, &m->source, (Span){0}, "BL4101", "cannot read publishing manifest: %s", strerror(error));
        return false;
    }
    return publish_manifest_decode(m, path, bytes, xpack, default_name, diag);
}

bool publish_manifest_decode(PublishManifest *m, const char *path, FileBytes bytes, bool xpack,
                             Text default_name, Diagnostic *diag)
{
    manifest_defaults(m, path, default_name, xpack);
    m->bytes = bytes;
    if (bytes.count > MANIFEST_LIMIT) {
        return invalid(m, diag, path, "is too large");
    }
    m->source.data = (const char *)m->bytes.data;
    m->source.length = m->bytes.count;
    if (m->source.length >= 3 && memcmp(m->source.data, "\xef\xbb\xbf", 3) == 0) {
        m->source.data += 3;
        m->source.length -= 3;
    }
    Value object;
    size_t position = 0;
    const char *failure = json_parse(&m->heap, (Text){m->source.data, m->source.length}, 0,
                                     (AllocationSite){0}, &object, &position);
    if (failure) {
        diagnostic_set(diag, &m->source, (Span){position, position}, "BL4101", "%s", failure);
        return false;
    }
    m->document = object;
    return read_manifest(m, object, xpack, diag);
}

void publish_manifest_destroy(PublishManifest *manifest)
{
    heap_destroy(&manifest->heap);
    arena_destroy(&manifest->arena);
    free(manifest->bytes.data);
    *manifest = (PublishManifest){0};
}
