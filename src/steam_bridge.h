#ifndef BLIT_STEAM_BRIDGE_H
#define BLIT_STEAM_BRIDGE_H

#include <stddef.h>
#include <stdint.h>

#define BLIT_STEAM_ABI 1u
#define BLIT_STEAM_ENTRY "blit_steam_bridge"

enum { BLIT_STEAM_ROWS = 64, BLIT_STEAM_TEXT = 4096, BLIT_STEAM_ERROR = 256 };
#define BLIT_STEAM_CLOUD_LIMIT (16u * 1024u * 1024u)

typedef enum {
    BLIT_STEAM_POLL, BLIT_STEAM_RESULT, BLIT_STEAM_CANCEL,
    BLIT_STEAM_ACHIEVED, BLIT_STEAM_UNLOCK, BLIT_STEAM_STORE_STATS,
    BLIT_STEAM_LEADERBOARD, BLIT_STEAM_UPLOAD_SCORE, BLIT_STEAM_LEADERBOARD_ENTRIES,
    BLIT_STEAM_CLOUD_SIZE, BLIT_STEAM_CLOUD_READ, BLIT_STEAM_CLOUD_WRITE,
    BLIT_STEAM_WORKSHOP_ITEMS, BLIT_STEAM_WORKSHOP_PATH, BLIT_STEAM_DLC,
    BLIT_STEAM_LOBBY_CREATE, BLIT_STEAM_LOBBY_FIND, BLIT_STEAM_LOBBY_JOIN, BLIT_STEAM_LOBBY_LEAVE,
    BLIT_STEAM_LOBBY_MEMBERS, BLIT_STEAM_LOBBY_GET, BLIT_STEAM_LOBBY_SET,
    BLIT_STEAM_PRESENCE, BLIT_STEAM_OVERLAY, BLIT_STEAM_OVERLAY_READY,
    BLIT_STEAM_INPUT_START, BLIT_STEAM_INPUT_STOP, BLIT_STEAM_INPUT_DIGITAL,
} BlitSteamOperation;

enum { BLIT_STEAM_OK, BLIT_STEAM_PENDING, BLIT_STEAM_MISSING, BLIT_STEAM_FAILED };

typedef struct {
    uint32_t operation;
    uint32_t flags;
    uint64_t id;
    uint64_t ticket;
    int64_t first;
    int64_t last;
    const char *name;
    const char *text;
    const void *data;
    void *output;
    size_t size;
} BlitSteamRequest;

typedef struct {
    uint64_t id;
    int32_t rank, score;
} BlitSteamRow;

typedef struct {
    uint32_t operation;
    uint32_t count;
    uint64_t id;
    int64_t value;
    BlitSteamRow rows[BLIT_STEAM_ROWS];
    char text[BLIT_STEAM_TEXT];
    char error[BLIT_STEAM_ERROR];
} BlitSteamReply;

typedef struct {
    uint32_t abi;
    uint32_t size;
    uint32_t (*initialize)(BlitSteamReply *reply);
    void (*shutdown)(void);
    uint32_t (*execute)(const BlitSteamRequest *request, BlitSteamReply *reply);
} BlitSteamBridge;

#ifdef __cplusplus
#define BLIT_STEAM_EXTERN extern "C"
#else
#define BLIT_STEAM_EXTERN extern
#endif

#ifdef _WIN32
#define BLIT_STEAM_EXPORT BLIT_STEAM_EXTERN __declspec(dllexport)
#else
#define BLIT_STEAM_EXPORT BLIT_STEAM_EXTERN __attribute__((visibility("default")))
#endif

#endif
