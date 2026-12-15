#include "steam_bridge.h"

#include <steam/steam_api.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

struct PendingCall {
    uint64_t ticket;
    SteamAPICall_t call;
    uint32_t operation;
    uint32_t status;
    BlitSteamReply reply;
};

PendingCall pending[BLIT_STEAM_ROWS]{};
InputActionSetHandle_t action_set;

uint32_t failure(BlitSteamReply &reply, const char *message)
{
    std::snprintf(reply.error, sizeof reply.error, "%s", message);
    return BLIT_STEAM_FAILED;
}

uint32_t answer(BlitSteamReply &reply, bool ok, const char *message)
{
    if (ok) {
        return BLIT_STEAM_OK;
    }
    return failure(reply, message);
}

uint32_t initialize(BlitSteamReply *reply)
{
    if (!SteamAPI_IsSteamRunning()) {
        return failure(*reply, "Steam client is not running");
    }
    SteamErrMsg details{};
    if (SteamAPI_InitEx(&details) != k_ESteamAPIInitResult_OK) {
        return failure(*reply, details[0] ? details : "Steam could not initialize for this app and account");
    }
    SteamAPI_ManualDispatch_Init();
    return BLIT_STEAM_OK;
}

void stop_input()
{
    if (action_set) {
        SteamInput()->Shutdown();
        action_set = 0;
    }
}

void shutdown()
{
    stop_input();
    for (auto &call : pending) {
        call = {};
    }
    SteamAPI_Shutdown();
}

template<class Result>
bool read_call(HSteamPipe pipe, SteamAPICall_t handle, Result &result)
{
    bool failed = false;
    return SteamAPI_ManualDispatch_GetAPICallResult(pipe, handle, &result, sizeof result, Result::k_iCallback, &failed) && !failed;
}

uint32_t finish_call(HSteamPipe pipe, PendingCall &entry)
{
    BlitSteamReply &reply = entry.reply;
    reply.operation = entry.operation;
    switch (entry.operation) {
    case BLIT_STEAM_LEADERBOARD: {
        LeaderboardFindResult_t found{};
        if (!read_call(pipe, entry.call, found)) { break; }
        if (!found.m_bLeaderboardFound) { return BLIT_STEAM_MISSING; }
        reply.id = found.m_hSteamLeaderboard;
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_UPLOAD_SCORE: {
        LeaderboardScoreUploaded_t uploaded{};
        if (!read_call(pipe, entry.call, uploaded) || !uploaded.m_bSuccess) { break; }
        reply.value = uploaded.m_bScoreChanged;
        reply.rows[0].rank = uploaded.m_nGlobalRankNew;
        reply.rows[0].score = uploaded.m_nScore;
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_LEADERBOARD_ENTRIES: {
        LeaderboardScoresDownloaded_t downloaded{};
        if (!read_call(pipe, entry.call, downloaded)) { break; }
        for (int i = 0; i < std::min(downloaded.m_cEntryCount, static_cast<int>(BLIT_STEAM_ROWS)); ++i) {
            LeaderboardEntry_t row{};
            if (!SteamUserStats()->GetDownloadedLeaderboardEntry(downloaded.m_hSteamLeaderboardEntries, i, &row, nullptr, 0)) {
                return failure(reply, "cannot read Steam leaderboard entries");
            }
            reply.rows[reply.count++] = {row.m_steamIDUser.ConvertToUint64(), row.m_nGlobalRank, row.m_nScore};
        }
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_LOBBY_CREATE: {
        LobbyCreated_t created{};
        if (!read_call(pipe, entry.call, created) || created.m_eResult != k_EResultOK) { break; }
        reply.id = created.m_ulSteamIDLobby;
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_LOBBY_FIND: {
        LobbyMatchList_t matches{};
        if (!read_call(pipe, entry.call, matches)) { break; }
        for (uint32_t i = 0; i < std::min(matches.m_nLobbiesMatching, static_cast<uint32_t>(BLIT_STEAM_ROWS)); ++i) {
            reply.rows[reply.count++].id = SteamMatchmaking()->GetLobbyByIndex(static_cast<int>(i)).ConvertToUint64();
        }
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_LOBBY_JOIN: {
        LobbyEnter_t joined{};
        if (!read_call(pipe, entry.call, joined) || joined.m_EChatRoomEnterResponse != k_EChatRoomEnterResponseSuccess) { break; }
        reply.id = joined.m_ulSteamIDLobby;
        return BLIT_STEAM_OK;
    }
    default: break;
    }
    return failure(reply, "Steam call completed with an error");
}

uint32_t collect_call(const BlitSteamRequest &request, BlitSteamReply &reply)
{
    for (auto &entry : pending) {
        if (!entry.ticket || entry.ticket != request.ticket) {
            continue;
        }
        if (request.operation == BLIT_STEAM_CANCEL) {
            entry = {};
            return BLIT_STEAM_OK;
        }
        if (entry.status == BLIT_STEAM_PENDING) {
            return BLIT_STEAM_PENDING;
        }
        reply = entry.reply;
        uint32_t status = entry.status;
        entry = {};
        return status;
    }
    return failure(reply, "unknown Steam request ticket");
}

uint32_t begin_call(const BlitSteamRequest &request, BlitSteamReply &reply)
{
    auto *end = pending + BLIT_STEAM_ROWS;
    if ((request.operation == BLIT_STEAM_LOBBY_FIND || request.operation == BLIT_STEAM_UPLOAD_SCORE) &&
        std::any_of(pending, end, [&request](const PendingCall &entry) { return entry.ticket && entry.operation == request.operation; })) {
        return failure(reply, "another Steam request of this kind is still pending");
    }
    auto *slot = std::find_if(pending, end, [](const PendingCall &entry) { return !entry.ticket; });
    if (slot == end) {
        return failure(reply, "pending Steam request limit exceeded");
    }
    SteamAPICall_t call = k_uAPICallInvalid;
    switch (request.operation) {
    case BLIT_STEAM_LEADERBOARD:
        call = SteamUserStats()->FindLeaderboard(request.name);
        break;
    case BLIT_STEAM_UPLOAD_SCORE:
        call = SteamUserStats()->UploadLeaderboardScore(request.id, request.flags ? k_ELeaderboardUploadScoreMethodKeepBest :
            k_ELeaderboardUploadScoreMethodForceUpdate, static_cast<int32>(request.first), nullptr, 0);
        break;
    case BLIT_STEAM_LEADERBOARD_ENTRIES:
        call = SteamUserStats()->DownloadLeaderboardEntries(request.id, k_ELeaderboardDataRequestGlobal,
            static_cast<int>(request.first), static_cast<int>(request.last));
        break;
    case BLIT_STEAM_LOBBY_CREATE:
        call = SteamMatchmaking()->CreateLobby(request.flags ? k_ELobbyTypePublic : k_ELobbyTypePrivate,
                                               static_cast<int>(request.first));
        break;
    case BLIT_STEAM_LOBBY_FIND:
        SteamMatchmaking()->AddRequestLobbyListResultCountFilter(static_cast<int>(request.first));
        if (request.name) {
            SteamMatchmaking()->AddRequestLobbyListStringFilter(request.name, request.text, k_ELobbyComparisonEqual);
        }
        call = SteamMatchmaking()->RequestLobbyList();
        break;
    case BLIT_STEAM_LOBBY_JOIN:
        call = SteamMatchmaking()->JoinLobby(CSteamID(static_cast<uint64>(request.id)));
        break;
    default: break;
    }
    if (call == k_uAPICallInvalid) {
        return failure(reply, "Steam rejected the request");
    }
    *slot = {request.ticket, call, request.operation, BLIT_STEAM_PENDING, {}};
    return BLIT_STEAM_OK;
}

void poll_callbacks()
{
    HSteamPipe pipe = SteamAPI_GetHSteamPipe();
    SteamAPI_ManualDispatch_RunFrame(pipe);
    CallbackMsg_t event{};
    for (unsigned i = 0; i < BLIT_STEAM_ROWS && SteamAPI_ManualDispatch_GetNextCallback(pipe, &event); ++i) {
        if (event.m_iCallback == SteamAPICallCompleted_t::k_iCallback &&
            event.m_cubParam == static_cast<int>(sizeof(SteamAPICallCompleted_t))) {
            SteamAPICallCompleted_t completed;
            std::memcpy(&completed, event.m_pubParam, sizeof completed);
            for (auto &entry : pending) {
                if (entry.ticket && entry.status == BLIT_STEAM_PENDING && entry.call == completed.m_hAsyncCall) {
                    entry.status = finish_call(pipe, entry);
                    break;
                }
            }
        }
        SteamAPI_ManualDispatch_FreeLastCallback(pipe);
    }
}

uint32_t cloud(const BlitSteamRequest &request, BlitSteamReply &reply)
{
    auto *storage = SteamRemoteStorage();
    if (!storage->IsCloudEnabledForAccount() || !storage->IsCloudEnabledForApp()) {
        return failure(reply, "Steam Cloud is disabled for the account or app");
    }
    if (request.operation == BLIT_STEAM_CLOUD_WRITE) {
        const char empty = '\0';
        return answer(reply, storage->FileWrite(request.name, request.size ? request.data : &empty,
                                               static_cast<int32>(request.size)), "Steam Cloud write failed");
    }
    if (!storage->FileExists(request.name)) {
        return BLIT_STEAM_MISSING;
    }
    int32 size = storage->GetFileSize(request.name);
    if (size < 0 || static_cast<uint32_t>(size) > BLIT_STEAM_CLOUD_LIMIT) {
        return failure(reply, "Steam Cloud file exceeds the size limit");
    }
    reply.value = size;
    if (request.operation == BLIT_STEAM_CLOUD_SIZE) {
        return BLIT_STEAM_OK;
    }
    return answer(reply, static_cast<size_t>(size) == request.size &&
                         (!size || storage->FileRead(request.name, request.output, size) == size), "Steam Cloud read failed");
}

uint32_t execute(const BlitSteamRequest *input, BlitSteamReply *output)
{
    auto &request = *input;
    auto &reply = *output;
    switch (request.operation) {
    case BLIT_STEAM_POLL:
        poll_callbacks();
        if (action_set) { SteamInput()->RunFrame(); }
        return BLIT_STEAM_OK;
    case BLIT_STEAM_RESULT: case BLIT_STEAM_CANCEL:
        return collect_call(request, reply);
    case BLIT_STEAM_LEADERBOARD: case BLIT_STEAM_UPLOAD_SCORE: case BLIT_STEAM_LEADERBOARD_ENTRIES:
    case BLIT_STEAM_LOBBY_CREATE: case BLIT_STEAM_LOBBY_FIND: case BLIT_STEAM_LOBBY_JOIN:
        return begin_call(request, reply);
    case BLIT_STEAM_ACHIEVED: {
        bool achieved = false;
        bool ok = SteamUserStats()->GetAchievement(request.name, &achieved);
        reply.value = achieved;
        return answer(reply, ok, "achievement is unavailable or stats are still loading");
    }
    case BLIT_STEAM_UNLOCK:
        return answer(reply, SteamUserStats()->SetAchievement(request.name), "cannot unlock the Steam achievement");
    case BLIT_STEAM_STORE_STATS:
        return answer(reply, SteamUserStats()->StoreStats(), "cannot store Steam achievements and stats");
    case BLIT_STEAM_CLOUD_SIZE: case BLIT_STEAM_CLOUD_READ: case BLIT_STEAM_CLOUD_WRITE:
        return cloud(request, reply);
    case BLIT_STEAM_WORKSHOP_ITEMS: {
        PublishedFileId_t ids[BLIT_STEAM_ROWS];
        reply.count = SteamUGC()->GetSubscribedItems(ids, BLIT_STEAM_ROWS);
        for (uint32_t i = 0; i < reply.count; ++i) { reply.rows[i].id = ids[i]; }
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_WORKSHOP_PATH: {
        uint64 size;
        uint32 updated;
        return SteamUGC()->GetItemInstallInfo(request.id, &size, reply.text, sizeof reply.text, &updated) ?
            BLIT_STEAM_OK : BLIT_STEAM_MISSING;
    }
    case BLIT_STEAM_DLC:
        reply.value = SteamApps()->BIsDlcInstalled(static_cast<AppId_t>(request.id));
        return BLIT_STEAM_OK;
    case BLIT_STEAM_LOBBY_LEAVE:
        SteamMatchmaking()->LeaveLobby(CSteamID(static_cast<uint64>(request.id)));
        return BLIT_STEAM_OK;
    case BLIT_STEAM_LOBBY_MEMBERS: {
        CSteamID lobby(static_cast<uint64>(request.id));
        int count = std::min(SteamMatchmaking()->GetNumLobbyMembers(lobby), static_cast<int>(BLIT_STEAM_ROWS));
        for (int i = 0; i < count; ++i) {
            reply.rows[reply.count++].id = SteamMatchmaking()->GetLobbyMemberByIndex(lobby, i).ConvertToUint64();
        }
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_LOBBY_GET: {
        const char *value = SteamMatchmaking()->GetLobbyData(CSteamID(static_cast<uint64>(request.id)), request.name);
        std::snprintf(reply.text, sizeof reply.text, "%s", value);
        return BLIT_STEAM_OK;
    }
    case BLIT_STEAM_LOBBY_SET:
        return answer(reply, SteamMatchmaking()->SetLobbyData(CSteamID(static_cast<uint64>(request.id)), request.name, request.text),
                      "cannot set Steam lobby metadata");
    case BLIT_STEAM_PRESENCE:
        return answer(reply, SteamFriends()->SetRichPresence(request.name, request.text), "cannot set Steam Rich Presence");
    case BLIT_STEAM_OVERLAY:
        if (!SteamUtils()->IsOverlayEnabled()) { return failure(reply, "Steam overlay is unavailable"); }
        SteamFriends()->ActivateGameOverlay(request.name);
        return BLIT_STEAM_OK;
    case BLIT_STEAM_OVERLAY_READY:
        reply.value = SteamUtils()->IsOverlayEnabled();
        return BLIT_STEAM_OK;
    case BLIT_STEAM_INPUT_START:
        stop_input();
        if (!SteamInput()->Init(true)) { return failure(reply, "cannot initialize Steam Input"); }
        action_set = SteamInput()->GetActionSetHandle(request.name);
        if (action_set) { return BLIT_STEAM_OK; }
        SteamInput()->Shutdown();
        return failure(reply, "Steam Input action set was not found");
    case BLIT_STEAM_INPUT_STOP:
        stop_input();
        return BLIT_STEAM_OK;
    case BLIT_STEAM_INPUT_DIGITAL: {
        if (!action_set) { return failure(reply, "Steam Input has not been started"); }
        InputDigitalActionHandle_t action = SteamInput()->GetDigitalActionHandle(request.name);
        if (!action) { return failure(reply, "Steam Input digital action was not found"); }
        InputHandle_t devices[STEAM_INPUT_MAX_COUNT];
        int count = SteamInput()->GetConnectedControllers(devices);
        if (request.first >= 0 && request.first < count) {
            InputHandle_t device = devices[request.first];
            SteamInput()->ActivateActionSet(device, action_set);
            InputDigitalActionData_t state = SteamInput()->GetDigitalActionData(device, action);
            reply.value = state.bActive && state.bState;
        }
        return BLIT_STEAM_OK;
    }
    default: return failure(reply, "unknown Steamworks bridge operation");
    }
}

} // namespace

BLIT_STEAM_EXPORT const BlitSteamBridge *blit_steam_bridge()
{
    static const BlitSteamBridge bridge = {BLIT_STEAM_ABI, sizeof(BlitSteamBridge), initialize, shutdown, execute};
    return &bridge;
}
