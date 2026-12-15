#ifndef BLIT_STEAM_H
#define BLIT_STEAM_H

#include "steam_bridge.h"

#include <stdbool.h>

typedef struct SDL_SharedObject SDL_SharedObject;

typedef struct {
    SDL_SharedObject *module;
    const BlitSteamBridge *bridge;
    uint64_t last_ticket;
    bool initialized;
} SteamRuntime;

const char *steam_initialize(SteamRuntime *steam, BlitSteamReply *reply);
void steam_shutdown(SteamRuntime *steam);
void steam_unload(SteamRuntime *steam);
uint32_t steam_execute(const SteamRuntime *steam, const BlitSteamRequest *request, BlitSteamReply *reply);

#endif
