#include "xpack.h"
#include "project_manifest.h"
#include "game_package.h"
#include "paths.h"
#include "semver.h"
#include "wire.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { XPACK_LIMIT = 128, XPACK_MANIFEST_LIMIT = 1024 * 1024 };

static const char *read_member(Archive *archive, const char *name, size_t limit, FileBytes *output)
{
    FileInfo info;
    Text member = text_from_cstr(name);
    if (!archive_info(archive, member, &info) || info.kind != FILE_REGULAR) {
        return "required archive member is missing";
    }
    if (info.size <= 0 || (uint64_t)info.size > limit) {
        return "archive member exceeds size limit or is empty";
    }
    return archive_read(archive, member, 0, (size_t)info.size, false, output);
}

void xpack_close(XPack *pack)
{
    if (pack) {
        archive_release(pack->archive);
        publish_manifest_destroy(&pack->manifest);
        free(pack);
    }
}

void xpacks_destroy(XPacks *packs)
{
    for (size_t i = 0; i < packs->count; ++i) {
        xpack_close(packs->data[i]);
    }
    free(packs->data);
    *packs = (XPacks){0};
}

XPack *xpack_find(const XPacks *packs, int64_t id)
{
    for (size_t i = 0; i < packs->count; ++i) {
        if (packs->data[i]->id == id) {
            return packs->data[i];
        }
    }
    return NULL;
}

static const XPack *find_identity(const XPacks *packs, Text id)
{
    for (size_t i = 0; i < packs->count; ++i) {
        if (text_equal(id, packs->data[i]->manifest.id)) {
            return packs->data[i];
        }
    }
    return NULL;
}

static const char *check_identity(Text id, Text version, const PublishManifest *manifest)
{
    if (!text_equal(id, manifest->game)) {
        return "XPack targets a different game ID";
    }
    Semver parsed;
    bool matches;
    if (!semver_parse(version, &parsed) || !semver_range(manifest->game_version, &parsed, &matches) || !matches) {
        return "XPack does not support this game version";
    }
    return NULL;
}

static const char *check_bundled_game(Archive *base, const PublishManifest *manifest)
{
    Heap heap = {0};
    Value game;
    const char *error = game_package_manifest(base, &heap, &game);
    if (!error) {
        error = check_identity(wire_text(wire_get(&heap, game, "id")),
                               wire_text(wire_get(&heap, game, "version")), manifest);
    }
    heap_destroy(&heap);
    return error;
}

static const char *check_source_game(const Program *game, const PublishManifest *manifest)
{
    char *path = NULL;
    int status = project_manifest_at(game->root, BLIT_PROJECT_FILE, &path);
    if (status && status != ENOENT) {
        free(path);
        return "cannot read the game's blit.project";
    }
    if (!path) path = path_combine(game->root, text_from_cstr(BLIT_LEGACY_PUBLISH_FILE));
    if (!path) {
        return "cannot allocate the game's publishing manifest path";
    }
    PublishManifest identity = {0};
    Diagnostic diagnostic = {0};
    const char *error = "cannot read the game's project manifest";
    if (publish_manifest_load(&identity, path, path_basename(game->root), false, &diagnostic)) {
        error = check_identity(identity.id, identity.version, manifest);
    }
    publish_manifest_destroy(&identity);
    free(path);
    return error;
}

static const char *verify_pack(const XPacks *packs, const Program *game, Archive *base,
                               const PublishManifest *manifest)
{
    if (find_identity(packs, manifest->id)) {
        return "an XPack with that ID is already mounted";
    }
    const char *error = base ? check_bundled_game(base, manifest) : check_source_game(game, manifest);
    if (error) {
        return error;
    }
    for (size_t i = 0; i < manifest->dependency_count; ++i) {
        const PackDependency *dependency = &manifest->dependencies[i];
        const XPack *found = find_identity(packs, dependency->id);
        if (!found) {
            return "mount the required XPack dependencies first";
        }
        Semver version;
        bool matches;
        if (!semver_parse(found->manifest.version, &version) ||
            !semver_range(dependency->range, &version, &matches) || !matches) {
            return "mounted XPack dependency has an incompatible version";
        }
    }
    return NULL;
}

const char *xpack_open(const Vfs *vfs, const char *path, const uint8_t *key, XPack **result)
{
    XPack *pack = calloc(1, sizeof *pack);
    if (!pack) {
        return "cannot allocate XPack metadata";
    }
    FileStream handle;
    int status = vfs_open(vfs, path, FILE_MODE_READ, &handle);
    if (status) {
        xpack_close(pack);
        return strerror(status);
    }
    const char *error = archive_open(&handle, key, &pack->archive);
    FileBytes manifest = {0};
    if (!error) {
        error = read_member(pack->archive, BLIT_XPACK_MANIFEST, XPACK_MANIFEST_LIMIT, &manifest);
    }
    if (!error) {
        Diagnostic diagnostic = {0};
        if (!publish_manifest_decode(&pack->manifest, "xpack.json", manifest, true, (Text){0}, &diagnostic)) {
            error = "invalid XPack manifest (check metadata and version ranges)";
        }
    }
    if (error) {
        xpack_close(pack);
    } else {
        FileInfo info;
        pack->has_scripts = archive_info(pack->archive, text_from_cstr(BLIT_GAME_PROGRAM), &info) &&
                            info.kind == FILE_REGULAR && info.size > 0;
        *result = pack;
    }
    return error;
}

const char *xpack_mount(XPacks *packs, Vfs *vfs, const Program *game, Archive *base_archive,
                        const char *path, const uint8_t *key, bool overlay, bool allow_scripts, int64_t *id,
                        bool *file_error)
{
    *file_error = false;
    if (packs->count >= XPACK_LIMIT) {
        return "active XPack limit reached";
    }
    XPack *pack;
    const char *error = xpack_open(vfs, path, key, &pack);
    if (error) {
        *file_error = !archive_key_error(error);
        return error;
    }
    error = verify_pack(packs, game, base_archive, &pack->manifest);
    if (!error && !overlay && text_equal(pack->manifest.mount, text_from_cstr("."))) {
        error = "an XPack at the project root requires an explicit overlay";
    }
    if (!error && !reserve(&packs->data, &packs->capacity, packs->count + 1, sizeof *packs->data)) {
        error = "cannot allocate XPack mount table";
    }
    if (!error) {
        error = vfs_mount(vfs, pack->archive, pack->manifest.mount, overlay, &pack->id);
    }
    if (error) {
        xpack_close(pack);
    } else {
        pack->allow_scripts = allow_scripts;
        packs->data[packs->count++] = pack;
        *id = pack->id;
    }
    return error;
}

static bool required_by_other(const XPacks *packs, Text id)
{
    for (size_t i = 0; i < packs->count; ++i) {
        const PublishManifest *manifest = &packs->data[i]->manifest;
        for (size_t j = 0; j < manifest->dependency_count; ++j) {
            if (text_equal(manifest->dependencies[j].id, id)) {
                return true;
            }
        }
    }
    return false;
}

const char *xpack_unmount(XPacks *packs, Vfs *vfs, int64_t id)
{
    for (size_t i = 0; i < packs->count; ++i) {
        XPack *pack = packs->data[i];
        if (pack->id != id) {
            continue;
        }
        if (required_by_other(packs, pack->manifest.id)) {
            return "another mounted XPack requires this pack";
        }
        if (!vfs_unmount(vfs, id)) {
            return "XPack mount is unavailable";
        }
        xpack_close(pack);
        --packs->count;
        memmove(packs->data + i, packs->data + i + 1, (packs->count - i) * sizeof *packs->data);
        return NULL;
    }
    return "unknown XPack mount id";
}

bool xpack_image(const XPack *pack, const char *root, Program *program, Diagnostic *diag)
{
    FileBytes bytes = {0};
    const char *error = read_member(pack->archive, BLIT_GAME_PROGRAM, BLIT_IMAGE_LIMIT, &bytes);
    bool ok = false;
    if (error) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4101", "cannot open XPack code: %s", error);
    } else {
        ok = program_image_read(program, &bytes, root, true, diag);
    }
    free(bytes.data);
    return ok;
}

Module *xpack_module(const Program *program, size_t first, size_t count, Text relative)
{
    char *normalized = NULL;
    const char *error = path_normalize(relative, &normalized);
    if (error || !archive_path_valid(text_from_cstr(normalized))) {
        free(normalized);
        return NULL;
    }
    Text path = text_from_cstr(normalized);
    Module *found = NULL;
    for (size_t i = first; i < first + count; ++i) {
        Module *module = program->order.data[i];
        if (text_equal(module->image_path, path)) {
            found = module;
            break;
        }
    }
    free(normalized);
    return found;
}
