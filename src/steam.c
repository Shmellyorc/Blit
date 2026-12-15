#include "steam.h"
#include "paths.h"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_loadso.h>

#include <stdio.h>
#include <stdlib.h>

#if defined(_WIN32)
#define STEAM_MODULE "blit-steam.dll"
#elif defined(__APPLE__)
#define STEAM_MODULE "blit-steam.dylib"
#else
#define STEAM_MODULE "blit-steam.so"
#endif

static const char *open_bridge(SteamRuntime *steam)
{
    const char *override = getenv("BLIT_STEAM_BRIDGE");
    const char *base = SDL_GetBasePath();
    char *candidate = !override && base ? path_combine(base, text_from_cstr(STEAM_MODULE)) : NULL;
    char *absolute = override || candidate ? path_real(override ? override : candidate, false) : NULL;
    free(candidate);
    if (!absolute) {
        return "optional Steamworks bridge is not installed";
    }
    SDL_SharedObject *module = SDL_LoadObject(absolute);
    free(absolute);
    if (!module) {
        return "cannot load the Steamworks bridge or its Steamworks redistributable";
    }
    typedef const BlitSteamBridge *(*Entry)(void);
    Entry entry = (Entry)SDL_LoadFunction(module, BLIT_STEAM_ENTRY);
    const BlitSteamBridge *bridge = entry ? entry() : NULL;
    if (!bridge || bridge->abi != BLIT_STEAM_ABI || bridge->size != sizeof *bridge ||
        !bridge->initialize || !bridge->shutdown || !bridge->execute) {
        SDL_UnloadObject(module);
        return "Steamworks bridge ABI is incompatible";
    }
    steam->module = module;
    steam->bridge = bridge;
    return NULL;
}

const char *steam_initialize(SteamRuntime *steam, BlitSteamReply *reply)
{
    if (steam->initialized) {
        return NULL;
    }
    if (!steam->module) {
        const char *error = open_bridge(steam);
        if (error) {
            return error;
        }
    }
    *reply = (BlitSteamReply){0};
    steam->initialized = steam->bridge->initialize(reply) == BLIT_STEAM_OK;
    reply->error[sizeof reply->error - 1] = '\0';
    return steam->initialized ? NULL : reply->error[0] ? reply->error : "Steamworks initialization failed";
}

void steam_shutdown(SteamRuntime *steam)
{
    if (steam->initialized) {
        steam->bridge->shutdown();
        steam->initialized = false;
    }
}

void steam_unload(SteamRuntime *steam)
{
    steam_shutdown(steam);
    if (steam->module) {
        SDL_UnloadObject(steam->module);
    }
    *steam = (SteamRuntime){0};
}

uint32_t steam_execute(const SteamRuntime *steam, const BlitSteamRequest *request, BlitSteamReply *reply)
{
    *reply = (BlitSteamReply){0};
    reply->operation = request->operation;
    if (!steam->initialized) {
        snprintf(reply->error, sizeof reply->error, "Steamworks is not initialized");
        return BLIT_STEAM_FAILED;
    }
    uint32_t status = steam->bridge->execute(request, reply);
    reply->text[sizeof reply->text - 1] = '\0';
    reply->error[sizeof reply->error - 1] = '\0';
    if (status > BLIT_STEAM_FAILED || reply->count > BLIT_STEAM_ROWS) {
        snprintf(reply->error, sizeof reply->error, "Steamworks bridge returned an invalid result");
        return BLIT_STEAM_FAILED;
    }
    return status;
}
