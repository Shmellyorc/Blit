#include "steam_bridge.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t operation;
    uint64_t ticket;
    unsigned ready;
} FixtureCall;

static FixtureCall pending[BLIT_STEAM_ROWS];
static uint8_t cloud[64];
static size_t cloud_size;
static unsigned polls;
static bool achieved, receiving_input;

static uint32_t fail(BlitSteamReply *reply, const char *error)
{
    snprintf(reply->error, sizeof reply->error, "%s", error);
    return BLIT_STEAM_FAILED;
}

static uint32_t start(BlitSteamReply *reply)
{
    return getenv("BLIT_FIXTURE_STEAM_STOPPED") ? fail(reply, "Steam client is not running") : BLIT_STEAM_OK;
}

static void stop(void)
{
    memset(pending, 0, sizeof pending);
    receiving_input = false;
}

static uint32_t complete(const BlitSteamRequest *request, BlitSteamReply *reply)
{
    for (size_t i = 0; i < BLIT_STEAM_ROWS; ++i) {
        FixtureCall *call = pending + i;
        if (call->ticket != request->ticket) {
            continue;
        }
        if (request->operation == BLIT_STEAM_CANCEL) {
            *call = (FixtureCall){0};
            return BLIT_STEAM_OK;
        }
        if (polls < call->ready) {
            return BLIT_STEAM_PENDING;
        }
        reply->operation = call->operation;
        *call = (FixtureCall){0};
        reply->id = UINT64_MAX;
        if (reply->operation == BLIT_STEAM_LOBBY_FIND || reply->operation == BLIT_STEAM_LEADERBOARD_ENTRIES) {
            reply->count = 1;
            reply->rows[0] = (BlitSteamRow){UINT64_MAX, 7, 42};
        }
        return BLIT_STEAM_OK;
    }
    return fail(reply, "unknown Steam request ticket");
}

static uint32_t execute(const BlitSteamRequest *request, BlitSteamReply *reply)
{
    switch (request->operation) {
    case BLIT_STEAM_POLL: ++polls; return BLIT_STEAM_OK;
    case BLIT_STEAM_CANCEL: case BLIT_STEAM_RESULT: return complete(request, reply);
    case BLIT_STEAM_LEADERBOARD: case BLIT_STEAM_LEADERBOARD_ENTRIES: case BLIT_STEAM_LOBBY_FIND:
    case BLIT_STEAM_LOBBY_CREATE: case BLIT_STEAM_LOBBY_JOIN:
        for (size_t i = 0; i < BLIT_STEAM_ROWS; ++i) {
            if (!pending[i].ticket) {
                pending[i] = (FixtureCall){request->operation, request->ticket, polls + 1};
                return BLIT_STEAM_OK;
            }
        }
        return fail(reply, "pending Steam request limit exceeded");
    case BLIT_STEAM_UNLOCK: achieved = true; return BLIT_STEAM_OK;
    case BLIT_STEAM_ACHIEVED: reply->value = achieved; return BLIT_STEAM_OK;
    case BLIT_STEAM_STORE_STATS: return BLIT_STEAM_OK;
    case BLIT_STEAM_CLOUD_WRITE:
        if (request->size > sizeof cloud) {
            return fail(reply, "fixture Cloud capacity exceeded");
        }
        cloud_size = request->size;
        if (cloud_size) {
            memcpy(cloud, request->data, cloud_size);
        }
        return BLIT_STEAM_OK;
    case BLIT_STEAM_CLOUD_SIZE: case BLIT_STEAM_CLOUD_READ:
        if (strcmp(request->name, "slot.blitsave") != 0) {
            return BLIT_STEAM_MISSING;
        }
        reply->value = (int64_t)cloud_size;
        if (request->operation == BLIT_STEAM_CLOUD_READ && request->size == cloud_size && cloud_size) {
            memcpy(request->output, cloud, cloud_size);
        }
        return BLIT_STEAM_OK;
    case BLIT_STEAM_WORKSHOP_ITEMS: case BLIT_STEAM_LOBBY_MEMBERS:
        reply->count = 1;
        reply->rows[0].id = UINT64_MAX;
        return BLIT_STEAM_OK;
    case BLIT_STEAM_WORKSHOP_PATH: {
        const char *directory = getenv("BLIT_FIXTURE_WORKSHOP");
        if (request->id != UINT64_MAX || !directory) {
            return BLIT_STEAM_MISSING;
        }
        snprintf(reply->text, sizeof reply->text, "%s", directory);
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_DLC: reply->value = request->id == 12; return BLIT_STEAM_OK;
    case BLIT_STEAM_LOBBY_GET:
        snprintf(reply->text, sizeof reply->text, "%s", "relay");
        return BLIT_STEAM_OK;
    case BLIT_STEAM_LOBBY_SET: case BLIT_STEAM_LOBBY_LEAVE: case BLIT_STEAM_PRESENCE:
        return BLIT_STEAM_OK;
    case BLIT_STEAM_OVERLAY_READY: reply->value = true; return BLIT_STEAM_OK;
    case BLIT_STEAM_INPUT_START: receiving_input = true; return BLIT_STEAM_OK;
    case BLIT_STEAM_INPUT_STOP: receiving_input = false; return BLIT_STEAM_OK;
    case BLIT_STEAM_INPUT_DIGITAL:
        reply->value = receiving_input && request->first == 0 && polls % 2 != 0;
        return BLIT_STEAM_OK;
    default: return fail(reply, "unexpected fixture operation");
    }
}

BLIT_STEAM_EXPORT const BlitSteamBridge *blit_steam_bridge(void)
{
    static BlitSteamBridge bridge = {BLIT_STEAM_ABI, sizeof(BlitSteamBridge), start, stop, execute};
    bridge.abi = getenv("BLIT_FIXTURE_STEAM_ABI") ? BLIT_STEAM_ABI + 1 : BLIT_STEAM_ABI;
    return &bridge;
}
