#include "publish_target.h"
#include "binary.h"
#include "game_package.h"
#include "paths.h"
#include "platform.h"
#include "program_image.h"
#include "wire.h"
#include "linux_system.h"

#include <SDL3/SDL_stdinc.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { RUNTIME_FORMAT = 1, NOTICE_LIMIT = 4 * 1024 * 1024, DESCRIPTOR_LIMIT = 4096 };

const char *const browser_runtime_files[BROWSER_RUNTIME_FILE_COUNT] = {
    "index.html", "blit-web.css", "blit-web.js", "blit-unicode.dat.gz", "blit-player.js", "blit-player.wasm",
};

typedef enum {
    BINARY_CONSOLE,
    BINARY_GUI,
    BINARY_LIBRARY,
} BinaryKind;

static bool bundle_error(Diagnostic *diag, PublishTarget target, const char *message)
{
    diagnostic_set(diag, NULL, (Span){0}, "BL4101", "%s runtime: %s", publish_target_name(target), message);
    return false;
}

static int read_file(const char *path, size_t limit, FileBytes *bytes)
{
    FileStream input = {0};
    int error = file_open(path, FILE_MODE_READ, &input);
    if (!error) {
        error = file_read(&input, limit, true, bytes);
    }
    int closed = file_close(&input);
    return error ? error : closed;
}

static bool read_exact(FileStream *file, int64_t offset, uint8_t *data, size_t size)
{
    size_t actual;
    return !file_seek(file, offset, SEEK_SET) && !file_read_into(file, data, size, &actual) && actual == size;
}

typedef struct {
    PublishTarget target;
    const FileNames *libraries;
    const char *name;
    Diagnostic *diag;
    const char *required_player;
} Imports;

static bool require_library(const Imports *imports, const char *name, bool windows)
{
    for (size_t i = 0; i < imports->libraries->count; ++i) {
        const char *item = imports->libraries->data[i];
        if ((windows ? SDL_strcasecmp(item, name) : strcmp(item, name)) == 0) {
            return true;
        }
    }
    diagnostic_set(imports->diag, NULL, (Span){0}, "BL4101",
                   "%s runtime: '%s' requires missing or non-relocatable library '%s'",
                   publish_target_name(imports->target), imports->name, name);
    return false;
}

static bool system_elf(const char *name)
{
    for (size_t i = 0; i < sizeof linux_system / sizeof *linux_system; ++i) {
        if (!strcmp(name, linux_system[i])) {
            return true;
        }
    }
    return false;
}

// Read from a file-backed string table without following pointers outside it.
static bool import_string(FileStream *file, uint64_t start, uint64_t length, uint64_t index, char name[512])
{
    if (index >= length) {
        return false;
    }
    size_t count = length - index > 512 ? 512 : (size_t)(length - index);
    return read_exact(file, (int64_t)(start + index), (uint8_t *)name, count) &&
           name[0] && memchr(name, 0, count);
}

static bool elf_dynamic(FileStream *file, const Imports *imports, BinaryKind kind,
                        uint64_t table, uint64_t count, uint64_t offset, uint64_t length)
{
    enum { PT_LOAD = 1, DT_NULL = 0, DT_NEEDED = 1, DT_STRTAB = 5, DT_STRSZ = 10,
           DT_SONAME = 14, DT_RPATH = 15, DT_RUNPATH = 29, DT_FLAGS_1 = 0x6ffffffb, DF_1_PIE = 0x08000000 };
    uint8_t entry[16];
    uint64_t strings = 0, size = 0, end = 0;
    for (; end + sizeof entry <= length; end += sizeof entry) {
        if (!read_exact(file, (int64_t)(offset + end), entry, sizeof entry)) {
            return false;
        }
        uint64_t tag = binary_load_word(entry, 8, true), value = binary_load_word(entry + 8, 8, true);
        if (tag == DT_NULL) {
            break;
        }
        if (tag == DT_FLAGS_1 && kind == BINARY_LIBRARY && (value & DF_1_PIE)) {
            return false;
        }
        if (tag == DT_STRTAB) {
            strings = value;
        } else if (tag == DT_STRSZ) {
            size = value;
        }
    }
    if (end + sizeof entry > length || !size) {
        return false;
    }
    // DT_STRTAB is a virtual address. Section headers may have been stripped.
    uint64_t start = 0;
    for (uint64_t i = 0; i < count; ++i) {
        uint8_t segment[56];
        if (!read_exact(file, (int64_t)(table + i * sizeof segment), segment, sizeof segment)) {
            return false;
        }
        uint64_t address = binary_load_word(segment + 16, 8, true);
        uint64_t bytes = binary_load_word(segment + 32, 8, true);
        if (binary_load_word(segment, 4, true) == PT_LOAD && strings >= address &&
            strings - address <= bytes && size <= bytes - (strings - address)) {
            start = binary_load_word(segment + 8, 8, true) + (strings - address);
            break;
        }
    }
    if (!start) {
        return false;
    }
    bool rpath = false, runpath = false;
    for (uint64_t pos = 0; pos < end; pos += sizeof entry) {
        if (!read_exact(file, (int64_t)(offset + pos), entry, sizeof entry)) {
            return false;
        }
        uint64_t tag = binary_load_word(entry, 8, true);
        if (tag != DT_NEEDED && tag != DT_SONAME && tag != DT_RPATH && tag != DT_RUNPATH) {
            continue;
        }
        char name[512];
        if (!import_string(file, start, size, binary_load_word(entry + 8, 8, true), name)) {
            return false;
        }
        if (tag == DT_NEEDED) {
            if (!system_elf(name) && !require_library(imports, name, false)) {
                return false;
            }
        } else if (tag == DT_SONAME) {
            if (strcmp(name, imports->name)) {
                return false;
            }
        } else {
            if (strcmp(name, kind == BINARY_LIBRARY ? "$ORIGIN" : "$ORIGIN/lib")) {
                return false;
            }
            rpath |= tag == DT_RPATH;
            runpath |= tag == DT_RUNPATH;
        }
    }
    // DT_RUNPATH alone doesn't reach grandchildren of the player.
    return kind == BINARY_LIBRARY || !imports->libraries->count || (rpath && !runpath);
}

static bool elf_segments(FileStream *file, const uint8_t header[64], BinaryKind kind, const Imports *imports)
{
    enum { PT_LOAD = 1, PT_DYNAMIC = 2, PT_INTERP = 3, PF_X = 1 };
    uint8_t segment[56];
    uint64_t entry = binary_load_word(header + 24, 8, true);
    uint64_t table = binary_load_word(header + 32, 8, true);
    uint64_t stride = binary_load_word(header + 54, 2, true);
    uint64_t count = binary_load_word(header + 56, 2, true);
    int64_t size;
    if (stride != sizeof segment || file_seek(file, 0, SEEK_END) || file_tell(file, &size) ||
        table > (uint64_t)size || stride * count > (uint64_t)size - table) {
        return false;
    }
    bool executable = false, interpreter = false;
    uint64_t dynamic = 0, bytes = 0;
    for (uint64_t i = 0; i < count; ++i) {
        if (!read_exact(file, (int64_t)(table + i * stride), segment, sizeof segment)) {
            return false;
        }
        uint64_t type = binary_load_word(segment, 4, true);
        uint64_t offset = binary_load_word(segment + 8, 8, true);
        uint64_t length = binary_load_word(segment + 32, 8, true);
        if (offset > (uint64_t)size || length > (uint64_t)size - offset) {
            return false;
        }
        if (type == PT_INTERP) {
            char path[512];
            const char *expected = imports->target == PUBLISH_LINUX_X64 ?
                                   "/lib64/ld-linux-x86-64.so.2" : "/lib/ld-linux-aarch64.so.1";
            if (interpreter || !import_string(file, offset, length, 0, path) || strcmp(path, expected)) {
                return false;
            }
            interpreter = true;
        } else if (type == PT_DYNAMIC) {
            dynamic = offset;
            bytes = length;
        } else if (type == PT_LOAD) {
            uint64_t flags = binary_load_word(segment + 4, 4, true);
            uint64_t address = binary_load_word(segment + 16, 8, true);
            uint64_t memory = binary_load_word(segment + 40, 8, true);
            executable |= (flags & PF_X) && length <= memory && entry >= address && entry - address < length;
        }
    }
    if (kind != BINARY_LIBRARY && (!entry || !executable || (dynamic && !interpreter))) {
        return false;
    }
    return dynamic ? elf_dynamic(file, imports, kind, table, count, dynamic, bytes) :
                     kind != BINARY_LIBRARY && binary_load_word(header + 16, 2, true) == 2;
}

static bool elf64(FileStream *file, PublishTarget target, BinaryKind kind, const Imports *imports)
{
    uint8_t header[64];
    if (!read_exact(file, 0, header, sizeof header) || memcmp(header, "\177ELF\002\001\001", 7) != 0) {
        return false;
    }
    uint64_t type = binary_load_word(header + 16, 2, true);
    uint64_t machine = binary_load_word(header + 18, 2, true);
    if (machine != (target == PUBLISH_LINUX_X64 ? 62u : 183u)) {
        return false;
    }
    return (type == 3 || (kind != BINARY_LIBRARY && type == 2)) && elf_segments(file, header, kind, imports);
}

// Runtime DLL imports are relative virtual addresses in the PE section table.
static bool pe_region(FileStream *file, int64_t table, uint64_t sections, uint64_t rva,
                      uint64_t *offset, uint64_t *available)
{
    uint8_t section[40];
    for (uint64_t i = 0; i < sections; ++i) {
        if (!read_exact(file, table + (int64_t)(i * sizeof section), section, sizeof section)) {
            return false;
        }
        uint64_t start = binary_load_word(section + 12, 4, true);
        uint64_t size = binary_load_word(section + 16, 4, true);
        if (rva >= start && rva - start < size) {
            *offset = binary_load_word(section + 20, 4, true) + (rva - start);
            *available = size - (rva - start);
            return true;
        }
    }
    return false;
}

static bool system_dll(const char *name)
{
    // Windows 10 system components and API sets. A redistributable CRT
    // or third-party DLL must be supplied by the target bundle.
    static const char *const system[] = {
        "advapi32.dll", "bcrypt.dll", "cfgmgr32.dll", "comctl32.dll", "comdlg32.dll", "crypt32.dll",
        "d3d11.dll", "d3d12.dll", "dbghelp.dll", "dnsapi.dll", "dwmapi.dll", "dxgi.dll", "gdi32.dll",
        "hid.dll", "imm32.dll", "iphlpapi.dll", "kernel32.dll", "msvcrt.dll", "ncrypt.dll", "normaliz.dll",
        "ntdll.dll", "ole32.dll", "oleaut32.dll", "opengl32.dll", "powrprof.dll", "psapi.dll", "rpcrt4.dll",
        "secur32.dll", "setupapi.dll", "shell32.dll", "shlwapi.dll", "ucrtbase.dll", "user32.dll",
        "userenv.dll", "usp10.dll", "uxtheme.dll", "version.dll", "winhttp.dll", "winmm.dll",
        "winspool.drv", "wintrust.dll", "ws2_32.dll", "wtsapi32.dll",
    };
    for (size_t i = 0; i < sizeof system / sizeof *system; ++i) {
        if (!SDL_strcasecmp(system[i], name)) {
            return true;
        }
    }
    return !SDL_strncasecmp(name, "api-ms-win-", 11) || !SDL_strncasecmp(name, "ext-ms-win-", 11);
}

static bool pe_imports(FileStream *file, const Imports *imports, int64_t optional, uint64_t size,
                       uint64_t sections, uint64_t directories, bool delayed)
{
    uint64_t index = delayed ? 13 : 1;
    if (index >= directories) {
        return true;
    }
    uint8_t row[32];
    if (112 + 8 * (index + 1) > size || !read_exact(file, optional + 112 + (int64_t)index * 8, row, 8)) {
        return false;
    }
    uint64_t rva = binary_load_word(row, 4, true), length = binary_load_word(row + 4, 4, true);
    if (!rva && !length) {
        return true;
    }
    int64_t table = optional + (int64_t)size;
    uint64_t start, bytes;
    if (!pe_region(file, table, sections, rva, &start, &bytes) || length > bytes) {
        return false;
    }
    size_t stride = delayed ? 32 : 20;
    for (uint64_t pos = 0; pos + stride <= length; pos += stride) {
        if (!read_exact(file, (int64_t)(start + pos), row, stride)) {
            return false;
        }
        uint64_t name_rva = binary_load_word(row + (delayed ? 4 : 12), 4, true);
        if (!name_rva) {
            return !memcmp(row, (uint8_t[32]){0}, stride);
        }
        uint64_t offset, available;
        char name[512];
        if (!pe_region(file, table, sections, name_rva, &offset, &available) ||
            !import_string(file, offset, available, 0, name) || strpbrk(name, "/\\:") ||
            (!system_dll(name) && !require_library(imports, name, true))) {
            return false;
        }
    }
    return false;
}

static bool pe64(FileStream *file, PublishTarget target, BinaryKind kind, const Imports *imports)
{
    uint8_t dos[64], pe[24], optional[112];
    if (!read_exact(file, 0, dos, sizeof dos) || memcmp(dos, "MZ", 2) != 0) {
        return false;
    }
    uint32_t offset = (uint32_t)binary_load_word(dos + 60, 4, true);
    if (offset < sizeof dos || !read_exact(file, offset, pe, sizeof pe) ||
        memcmp(pe, "PE\0\0", 4) != 0 || binary_load_word(pe + 20, 2, true) < sizeof optional ||
        !read_exact(file, (int64_t)offset + (int64_t)sizeof pe, optional, sizeof optional)) {
        return false;
    }
    uint64_t machine = binary_load_word(pe + 4, 2, true);
    uint64_t flags = binary_load_word(pe + 22, 2, true);
    uint64_t subsystem = binary_load_word(optional + 68, 2, true);
    if (machine != (target == PUBLISH_WINDOWS_X64 ? 0x8664u : 0xaa64u) ||
        !(flags & 2u) || binary_load_word(optional, 2, true) != 0x20b) {
        return false;
    }
    bool dll = (flags & 0x2000u) != 0;
    uint64_t size = binary_load_word(pe + 20, 2, true), sections = binary_load_word(pe + 6, 2, true);
    uint64_t directories = binary_load_word(optional + 108, 4, true);
    return (kind == BINARY_LIBRARY ? dll : !dll && subsystem == (kind == BINARY_CONSOLE ? 3u : 2u)) &&
           sections && sections <= 96 && directories <= (size - sizeof optional) / 8 &&
           pe_imports(file, imports, (int64_t)offset + 24, size, sections, directories, false) &&
           pe_imports(file, imports, (int64_t)offset + 24, size, sections, directories, true);
}

static bool macho_slice(FileStream *file, int64_t offset, uint64_t size, uint32_t machine, BinaryKind kind,
                        const Imports *imports)
{
    enum { MH_EXECUTE = 2, MH_DYLIB = 6, MACOS_VERSION_MIN = 0x24, BUILD_VERSION = 0x32, PLATFORM_MACOS = 1 };
    uint8_t header[32];
    if (size < sizeof header || !read_exact(file, offset, header, sizeof header) ||
        binary_load_word(header, 4, true) != 0xfeedfacfu ||
        binary_load_word(header + 4, 4, true) != machine ||
        binary_load_word(header + 12, 4, true) != (kind == BINARY_LIBRARY ? MH_DYLIB : MH_EXECUTE)) {
        return false;
    }
    uint8_t command[8];
    uint64_t count = binary_load_word(header + 16, 4, true);
    uint64_t remaining = binary_load_word(header + 20, 4, true);
    if (remaining > size - sizeof header || count > remaining / sizeof command) {
        return false;
    }
    offset += (int64_t)sizeof header;
    bool relative_search = false, uses_search = false;
    bool has_build_version = false, macos_build = false, macos_version_min = false;
    for (uint64_t i = 0; i < count; ++i) {
        if (remaining < sizeof command || !read_exact(file, offset, command, sizeof command)) {
            return false;
        }
        uint64_t type = binary_load_word(command, 4, true);
        uint64_t length = binary_load_word(command + 4, 4, true);
        if (length < sizeof command || length > remaining || length % 8 != 0) {
            return false;
        }
        if (type == BUILD_VERSION) {
            uint8_t build[24];
            if (length < sizeof build || !read_exact(file, offset, build, sizeof build) ||
                length != sizeof build + binary_load_word(build + 20, 4, true) * 8) {
                return false;
            }
            has_build_version = true;
            macos_build |= binary_load_word(build + 8, 4, true) == PLATFORM_MACOS;
        } else if (type == MACOS_VERSION_MIN) {
            if (length != 16) {
                return false;
            }
            macos_version_min = true;
        } else if (type == 0x8000001c || type == 0xc || type == 0x80000018 || type == 0x8000001f ||
                   type == 0x20 || type == 0x80000023) {
            // LC_RPATH and the load, weak, re-export, lazy and upward dylib commands.
            bool search = type == 0x8000001c;
            uint8_t field[4];
            char path[512];
            if (length < (search ? 12u : 24u) || !read_exact(file, offset + 8, field, sizeof field) ||
                !import_string(file, (uint64_t)offset, length, binary_load_word(field, 4, true), path)) {
                return false;
            }
            const char *frameworks = "@executable_path/../Frameworks";
            if (search) {
                if (strcmp(path, frameworks) && strcmp(path, kind == BINARY_LIBRARY ?
                                                       "@loader_path" : "@loader_path/../Frameworks")) {
                    return false;
                }
                relative_search = true;
            } else if (!strncmp(path, "/usr/lib/", 9) || !strncmp(path, "/System/Library/", 16)) {
                if (strstr(path, "/../")) {
                    return false;
                }
            } else {
                const char *name = path;
                if (!strncmp(path, "@rpath/", 7)) {
                    uses_search = true;
                    name += 7;
                } else if (kind == BINARY_LIBRARY && !strncmp(path, "@loader_path/", 13)) {
                    name += 13;
                } else if (!strncmp(path, "@executable_path/../Frameworks/", sizeof "@executable_path/../Frameworks/" - 1)) {
                    name += sizeof "@executable_path/../Frameworks/" - 1;
                } else if (kind != BINARY_LIBRARY && !strncmp(path, "@loader_path/../Frameworks/", sizeof "@loader_path/../Frameworks/" - 1)) {
                    name += sizeof "@loader_path/../Frameworks/" - 1;
                }
                if (name == path || !require_library(imports, name, false)) {
                    return false;
                }
            }
        }
        remaining -= length;
        offset += (int64_t)length;
    }
    return remaining == 0 && (!uses_search || relative_search || kind == BINARY_LIBRARY) &&
           (has_build_version ? macos_build : macos_version_min);
}

// Check the executable itself so a stale player copied into a current bundle
// cannot inherit its capabilities. Keep the overlap for split markers.
static bool player_supports_addition(FileStream *file, int64_t start, uint64_t size, const Imports *imports)
{
    const char marker[] = BLIT_STRING_ADDITION_MARKER;
    const size_t length = sizeof marker - 1;
    uint8_t block[32768];
    while (size >= length) {
        size_t bytes = size < sizeof block ? (size_t)size : sizeof block;
        if (!read_exact(file, start, block, bytes)) break;
        const uint8_t *p = block;
        const uint8_t *end = block + bytes - length + 1;
        while (p < end && (p = memchr(p, marker[0], (size_t)(end - p)))) {
            if (!memcmp(p, marker, length)) return true;
            ++p;
        }
        start += (int64_t)(bytes - length + 1);
        size -= bytes - length + 1;
    }
    diagnostic_set(imports->diag, NULL, (Span){0}, "BL4101",
                   "%s runtime: '%s' lacks required runtime level 2 (string addition). "
                   "Install the matching SDK runtime and rebuild",
                   publish_target_name(imports->target), imports->required_player);
    return false;
}

static bool universal(FileStream *file, BinaryKind kind, const Imports *imports)
{
    uint8_t header[8];
    int64_t length;
    if (file_seek(file, 0, SEEK_END) || file_tell(file, &length) || length < 8 ||
        !read_exact(file, 0, header, sizeof header)) {
        return false;
    }
    uint64_t magic = binary_load_word(header, 4, false);
    bool fat64 = magic == 0xcafebabfu;
    if (!fat64 && magic != 0xcafebabeu) {
        return false;
    }
    uint64_t count = binary_load_word(header + 4, 4, false);
    unsigned stride = fat64 ? 32u : 20u;
    uint64_t table_end = sizeof header + count * stride;
    if (count < 2 || count > 32 || table_end > (uint64_t)length) {
        return false;
    }
    bool x64 = false, arm64 = false;
    for (size_t i = 0; i < count; ++i) {
        uint8_t row[32];
        int64_t at = (int64_t)sizeof header + (int64_t)(i * stride);
        if (!read_exact(file, at, row, stride)) {
            return false;
        }
        uint32_t machine = (uint32_t)binary_load_word(row, 4, false);
        unsigned width = fat64 ? 8u : 4u;
        uint64_t offset = binary_load_word(row + 8, width, false);
        uint64_t size = binary_load_word(row + 8 + width, width, false);
        if (offset < table_end || offset > (uint64_t)length ||
            size > (uint64_t)length - offset || !macho_slice(file, (int64_t)offset, size, machine, kind, imports)) {
            return false;
        }
        if (imports->required_player && !player_supports_addition(file, (int64_t)offset, size, imports)) {
            return false;
        }
        x64 |= machine == 0x01000007u;
        arm64 |= machine == 0x0100000cu;
    }
    return x64 && arm64;
}

static bool wasm_u32(FileStream *file, int64_t *offset, int64_t end, uint32_t *value)
{
    *value = 0;
    for (unsigned shift = 0; shift < 32; shift += 7) {
        uint8_t byte;
        if (*offset >= end || !read_exact(file, (*offset)++, &byte, 1) || (shift == 28 && byte > 15)) {
            return false;
        }
        *value |= (uint32_t)(byte & 127) << shift;
        if (!(byte & 128)) {
            return true;
        }
    }
    return false;
}

static bool wasm_player(FileStream *file, PublishTarget target, uint32_t expected_pages)
{
    enum { MEMORY_SECTION = 5, HAS_MAXIMUM = 1, MEMORY64 = 4 };
    uint8_t header[8];
    int64_t size;
    if (file_seek(file, 0, SEEK_END) || file_tell(file, &size) ||
        !read_exact(file, 0, header, sizeof header) || memcmp(header, "\0asm\x01\0\0\0", 8) != 0) {
        return false;
    }
    for (int64_t offset = sizeof header; offset < size;) {
        uint8_t section;
        uint32_t length;
        if (!read_exact(file, offset++, &section, 1) ||
            !wasm_u32(file, &offset, size, &length) || length > (uint64_t)(size - offset)) {
            return false;
        }
        int64_t end = offset + length;
        if (section == MEMORY_SECTION) {
            // The browser player defines a single linear memory in the module.
            uint32_t count, flags, initial, maximum;
            uint32_t expected_flags = HAS_MAXIMUM | (target == PUBLISH_WEB_WASM64 ? MEMORY64 : 0);
            return wasm_u32(file, &offset, end, &count) && count == 1 &&
                   wasm_u32(file, &offset, end, &flags) && flags == expected_flags &&
                   wasm_u32(file, &offset, end, &initial) && wasm_u32(file, &offset, end, &maximum) &&
                   offset == end && initial < maximum && maximum == expected_pages;
        }
        offset = end;
    }
    return false;
}

static bool check_binary(const char *path, PublishTarget target, BinaryKind kind, uint32_t memory_pages,
                         const FileNames *libraries, const char *name, bool string_addition, Diagnostic *diag)
{
    FileStream input;
    if (file_open(path, FILE_MODE_READ, &input)) {
        return false;
    }
    Imports imports = {target, libraries, name, diag, string_addition ? path : NULL};
    bool valid;
    switch (target) {
    case PUBLISH_LINUX_X64: case PUBLISH_LINUX_ARM64:
        valid = elf64(&input, target, kind, &imports);
        break;
    case PUBLISH_WINDOWS_X64: case PUBLISH_WINDOWS_ARM64:
        valid = pe64(&input, target, kind, &imports);
        break;
    case PUBLISH_MACOS_UNIVERSAL:
        valid = universal(&input, kind, &imports);
        break;
    case PUBLISH_WEB_WASM32: case PUBLISH_WEB_WASM64:
        valid = wasm_player(&input, target, memory_pages);
        break;
    default:
        valid = false;
        break;
    }
    if (valid && string_addition && target != PUBLISH_MACOS_UNIVERSAL) {
        int64_t size;
        valid = !file_seek(&input, 0, SEEK_END) && !file_tell(&input, &size) && size > 0 &&
                player_supports_addition(&input, 0, (uint64_t)size, &imports);
    }
    file_close(&input);
    return valid;
}

static int check_descriptor(const char *root, PublishTarget target)
{
    char *path = path_combine(root, text_from_cstr("runtime.json"));
    if (!path) {
        return ENOMEM;
    }
    FileBytes bytes = {0};
    int error = read_file(path, DESCRIPTOR_LIMIT, &bytes);
    free(path);
    if (!error) {
        Heap heap = {0};
        size_t offset;
        Value object;
        const char *failure = json_parse(&heap, (Text){(const char *)bytes.data, bytes.count}, 0,
                                         (AllocationSite){0}, &object, &offset);
        int64_t format;
        if (failure || !value_as_integer(wire_get(&heap, object, "format"), &format) ||
            format != RUNTIME_FORMAT ||
            !text_equal(wire_text(wire_get(&heap, object, "version")), text_from_cstr(BLIT_SDK_VERSION)) ||
            publish_target_parse(wire_text(wire_get(&heap, object, "target"))) != target) {
            error = EINVAL;
        }
        heap_destroy(&heap);
    }
    free(bytes.data);
    return error;
}

static bool library_name(Text name, PublishTarget target)
{
    if (target == PUBLISH_WINDOWS_X64 || target == PUBLISH_WINDOWS_ARM64) {
        return name.length > 4 && name.data[0] != '.' && !SDL_strcasecmp(name.data + name.length - 4, ".dll") &&
               !system_dll(name.data);
    }
    const char *suffix = target == PUBLISH_MACOS_UNIVERSAL ? ".dylib" : ".so";
    size_t length = strlen(suffix);
    for (size_t i = 1; i + length <= name.length; ++i) {
        if (memcmp(name.data + i, suffix, length) == 0 &&
            (i + length == name.length || (suffix[1] == 's' && name.data[i + length] == '.'))) {
            return name.data[0] != '.';
        }
    }
    return false;
}

static int find_library_files(RuntimeBundle *bundle, PublishTarget target, Diagnostic *diag)
{
    char *path = path_combine(bundle->root, text_from_cstr("lib"));
    if (!path) {
        return ENOMEM;
    }
    int error = file_list(path, &bundle->libraries);
    if (error == ENOENT) {
        error = 0;
    }
    for (size_t i = 0; !error && i < bundle->libraries.count; ++i) {
        Text name = text_from_cstr(bundle->libraries.data[i]);
        if (!library_name(name, target)) {
            error = EINVAL;
            break;
        }
        char *item = path_combine(path, name);
        FileInfo info = {0};
        error = item ? file_info_nofollow(item, &info) : ENOMEM;
        if (!error && info.kind != FILE_REGULAR) {
            error = EINVAL;
        }
        if (!error && (!check_binary(item, target, BINARY_LIBRARY, 0, &bundle->libraries, name.data, false, diag) ||
                       ((target == PUBLISH_LINUX_X64 || target == PUBLISH_LINUX_ARM64) && system_elf(name.data)))) {
            diagnostic_set(diag, NULL, (Span){0}, "BL4101",
                           "%s runtime: shared library '%s' has a different binary format, platform or architecture",
                           publish_target_name(target), bundle->libraries.data[i]);
            error = EINVAL;
        }
        free(item);
    }
    free(path);
    return error;
}

static const char *player_name(PublishTarget target, bool console)
{
    if (publish_target_platform(target) == HOST_WEB) {
        return "blit-player.wasm";
    }
    if (target == PUBLISH_WINDOWS_X64 || target == PUBLISH_WINDOWS_ARM64) {
        return console ? "blit-player.exe" : "blit-player-gui.exe";
    }
    return "blit-player";
}

static int check_browser_files(const char *directory, const char *player_directory, PublishTarget target,
                               PublishMemory memory, Diagnostic *diag)
{
    for (size_t i = 0; i < BROWSER_RUNTIME_FILE_COUNT; ++i) {
        FileInfo info = {0};
        const char *root = i < BROWSER_RUNTIME_PLAYER_INDEX ? directory : player_directory;
        char *path = path_combine(root, text_from_cstr(browser_runtime_files[i]));
        int error = path ? file_info_nofollow(path, &info) : ENOMEM;
        if (error || info.kind != FILE_REGULAR || info.size <= 0) {
            diagnostic_set(diag, NULL, (Span){0}, "BL4101",
                           "%s runtime: bundle unavailable or invalid for memory mode '%s': '%s': %s. "
                           "Install the matching SDK runtime",
                           publish_target_name(target), publish_memory_name(memory),
                           path ? path : browser_runtime_files[i], error ? strerror(error) : "expected a nonempty file");
            free(path);
            return error ? error : EINVAL;
        }
        free(path);
    }
    return 0;
}

static char *executable_directory(void)
{
    char *raw = platform_executable();
    char *absolute = raw ? path_real(raw, false) : NULL;
    char *dir = absolute ? path_directory(absolute) : NULL;
    free(raw);
    free(absolute);
    return dir;
}

bool runtime_bundle_find(PublishTarget target, PublishMemory memory, bool console, bool string_addition,
                         RuntimeBundle *bundle, Diagnostic *diag)
{
    char *home = executable_directory();
    const char *runtime_dir = getenv("BLIT_RUNTIME_DIR");
    bool override = runtime_dir && *runtime_dir;
    char *default_dir = home && !override ? path_combine(home, text_from_cstr("../share/blit/targets")) : NULL;
    const char *available = override ? runtime_dir : default_dir;
    bundle->root = available ? path_combine(available, text_from_cstr(publish_target_name(target))) : NULL;
    free(default_dir);
    int error = bundle->root ? check_descriptor(bundle->root, target) : ENOENT;
    char *bin = NULL;
    char *variant_bin = NULL;
    bool browser = publish_target_platform(target) == HOST_WEB;
    bool linux_player = target == PUBLISH_LINUX_X64 || target == PUBLISH_LINUX_ARM64;
    if (!error) {
        bin = path_combine(bundle->root, text_from_cstr("bin"));
        if (!bin) {
            error = ENOMEM;
        } else if (browser) {
            PublishMemory variant = publish_memory_variant(target, memory);
            if (variant != PUBLISH_MEMORY_NORMAL) {
                variant_bin = path_combine(bin, text_from_cstr(publish_memory_name(variant)));
            }
            error = variant != PUBLISH_MEMORY_NORMAL && !variant_bin ? ENOMEM :
                    check_browser_files(bin, variant_bin ? variant_bin : bin, target, memory, diag);
        } else {
            error = find_library_files(bundle, target, diag);
        }
    } else if (error == ENOENT && !override && target == publish_host_target()) {
        free(bundle->root);
        bundle->root = linux_player && home ? path_combine(home, text_from_cstr("blit-runtime")) : NULL;
        bin = home;
        home = NULL;
        error = !bin ? ENOENT : !linux_player ? 0 : !bundle->root ? ENOMEM :
                find_library_files(bundle, target, diag);
    }
    if (!error && bundle->root) {
        char *notices = path_combine(bundle->root, text_from_cstr("DEPENDENCIES.txt"));
        error = notices ? read_file(notices, NOTICE_LIMIT, &bundle->notices) : ENOMEM;
        free(notices);
        if (error == ENOENT && !bundle->libraries.count) {
            error = 0;
        }
        if (error || (bundle->libraries.count && !bundle->notices.count)) {
            free(home);
            free(bin);
            free(variant_bin);
            return bundle_error(diag, target, "bundled libraries require a readable DEPENDENCIES.txt");
        }
    }
    free(home);
    if (error) {
        free(bin);
        free(variant_bin);
        if (browser) {
            diagnostic_set(diag, NULL, (Span){0}, "BL4101",
                           "%s runtime: bundle unavailable or invalid for memory mode '%s'; install its SDK runtime",
                           publish_target_name(target), publish_memory_name(memory));
            return false;
        }
        return bundle_error(diag, target, error == ENOENT ?
                            "bundle unavailable; install its runtime target or set BLIT_RUNTIME_DIR" :
                            "bundle version, target or layout is invalid");
    }
    char *candidate = path_combine(variant_bin ? variant_bin : bin, text_from_cstr(player_name(target, console)));
    bundle->player = candidate ? path_real(candidate, false) : NULL;
    if (!bundle->player && candidate) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4101",
                       "%s runtime: cannot open player '%s': %s. Install the matching SDK runtime",
                       publish_target_name(target), candidate, strerror(errno));
    }
    free(candidate);
    free(bin);
    free(variant_bin);
    uint32_t memory_pages = browser ? publish_memory_pages(target, memory) : 0;
    if (!bundle->player || !check_binary(bundle->player, target, console ? BINARY_CONSOLE : BINARY_GUI, memory_pages,
                                         &bundle->libraries, player_name(target, console), string_addition, diag)) {
        if (browser) {
            diagnostic_set(diag, NULL, (Span){0}, "BL4101",
                           "%s runtime: player has a different executable format, architecture or memory limit for mode '%s' (%u MiB)",
                           publish_target_name(target), publish_memory_name(memory), memory_pages / 16);
            return false;
        }
        return bundle_error(diag, target, "player is missing or has a different executable format, platform, architecture or subsystem");
    }
    if (linux_player && !bundle->notices.count) {
        return bundle_error(diag, target, "Linux runtime requires a readable DEPENDENCIES.txt");
    }
    return true;
}

bool runtime_check_native(const RuntimeBundle *bundle, const char *path, PublishTarget target, Diagnostic *diag)
{
    return check_binary(path, target, BINARY_LIBRARY, 0, &bundle->libraries, BLIT_GAME_NATIVE, false, diag) ||
           bundle_error(diag, target, "native module has incompatible format, architecture or dependencies");
}

void runtime_bundle_destroy(RuntimeBundle *bundle)
{
    file_names_destroy(&bundle->libraries);
    free(bundle->notices.data);
    free(bundle->player);
    free(bundle->root);
    *bundle = (RuntimeBundle){0};
}
