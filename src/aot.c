#include "aot.h"
#include "paths.h"

#include <SDL3/SDL_loadso.h>
#include <monocypher.h>
#include <stdlib.h>
#include <string.h>

const char *aot_open(AotModule *result, const char *path, const Program *program, const FileBytes *image)
{
    char *absolute = path_real(path, false);
    SDL_SharedObject *library = absolute ? SDL_LoadObject(absolute) : NULL;
    free(absolute);
    if (!library) {
        return "cannot load the native C module";
    }
    typedef const NativeModule *(*Entry)(void);
    Entry entry = (Entry)SDL_LoadFunction(library, "blit_native_module");
    const NativeModule *module = entry ? entry() : NULL;
    uint8_t digest[BLIT_NATIVE_DIGEST_SIZE];
    crypto_blake2b(digest, sizeof digest, image->data, image->count);
    if (!module || module->abi != BLIT_NATIVE_ABI || module->function_count != program->functions.count ||
        memcmp(module->digest, digest, sizeof digest) || !module->functions) {
        SDL_UnloadObject(library);
        return "native C module does not match the program image or runtime ABI";
    }
    *result = (AotModule){library, module};
    return NULL;
}

void aot_close(AotModule *module)
{
    if (module->library) {
        SDL_UnloadObject(module->library);
    }
    *module = (AotModule){0};
}
