#include "network.h"

#include <enet/enet.h>

#include <stdlib.h>
#include <string.h>

static const uint8_t protocol_magic[] = {'B', 'N', 1};
enum { WIRE_HEADER = sizeof protocol_magic + 1 };
#define PEER_QUEUE_LIMIT ((size_t)1024 * 1024)

typedef struct {
    uint32_t generation;
    size_t queued;
    bool active;
} PeerSlot;

struct NetworkHost {
    ENetHost *transport;
    PeerSlot *peers;
    ObjectHandle signals[NET_EVENT_COUNT];
    RpcRegistry rpc;
    uint16_t port;
    bool polling;
};

bool network_start(void)
{
    return enet_initialize() == 0;
}

void network_stop(void)
{
    enet_deinitialize();
}

static const char *resolve_address(Text name, unsigned port, ENetAddress *result)
{
    if (!name.length || name.length >= 256 || memchr(name.data, '\0', name.length)) {
        return "address must contain 1..255 bytes";
    }
    char address[256];
    memcpy(address, name.data, name.length);
    address[name.length] = '\0';
    result->port = (enet_uint16)port;
    if (enet_address_set_host(result, address) != 0) {
        return "cannot resolve IPv4 host";
    }
    return NULL;
}

const char *network_host_create(Text address, unsigned port, bool listen, size_t peers, size_t channels, NetworkHost **result)
{
    ENetAddress endpoint = {0};
    const char *failure = listen ? resolve_address(address, port, &endpoint) : NULL;
    if (failure) {
        return failure;
    }
    NetworkHost *host = calloc(1, sizeof *host);
    if (!host) {
        return "out of memory allocating network host";
    }
    host->peers = calloc(peers, sizeof *host->peers);
    host->transport = host->peers ? enet_host_create(&endpoint, peers, channels, 0, 0) : NULL;
    if (!host->transport) {
        network_host_destroy(host);
        return "cannot open ENet host socket";
    }
    ENetAddress bound;
    if (enet_socket_get_address(host->transport->socket, &bound) != 0) {
        network_host_destroy(host);
        return "cannot read bound ENet port";
    }
    host->port = bound.port;
    host->transport->maximumPacketSize = NETWORK_PAYLOAD_LIMIT + WIRE_HEADER;
    host->transport->maximumWaitingData = PEER_QUEUE_LIMIT;
    *result = host;
    return NULL;
}

void network_host_destroy(NetworkHost *host)
{
    if (host) {
        if (host->transport) {
            enet_host_destroy(host->transport);
        }
        rpc_registry_destroy(&host->rpc);
        free(host->peers);
        free(host);
    }
}

RpcRegistry *network_rpc_registry(NetworkHost *host)
{
    return &host->rpc;
}

size_t network_connected_peers(const NetworkHost *host, ObjectHandle *result)
{
    size_t count = 0;
    for (size_t i = 0; i < host->transport->peerCount; ++i) {
        if (host->peers[i].active && host->transport->peers[i].state == ENET_PEER_STATE_CONNECTED) {
            result[count++] = (ObjectHandle){(uint32_t)i, host->peers[i].generation};
        }
    }
    return count;
}

unsigned network_host_port(const NetworkHost *host)
{
    ENetAddress bound;
    return enet_socket_get_address(host->transport->socket, &bound) == 0 ? bound.port : host->port;
}

ObjectHandle network_signal(const NetworkHost *host, NetworkEventKind kind)
{
    return host->signals[kind];
}

void network_set_signal(NetworkHost *host, NetworkEventKind kind, ObjectHandle signal)
{
    host->signals[kind] = signal;
}

bool network_begin_poll(NetworkHost *host)
{
    if (host->polling) {
        return false;
    }
    host->polling = true;
    return true;
}

void network_end_poll(NetworkHost *host)
{
    host->polling = false;
}

void network_flush(NetworkHost *host)
{
    enet_host_flush(host->transport);
}

bool network_peer_alive(const NetworkHost *host, ObjectHandle id)
{
    return host && id.generation && id.index < host->transport->peerCount &&
           host->peers[id.index].active && host->peers[id.index].generation == id.generation;
}

static ENetPeer *resolve_peer(const NetworkHost *host, ObjectHandle id)
{
    return network_peer_alive(host, id) ? host->transport->peers + id.index : NULL;
}

static ObjectHandle identify_peer(NetworkHost *host, ENetPeer *peer, bool admit)
{
    uint32_t index = (uint32_t)(peer - host->transport->peers);
    PeerSlot *slot = host->peers + index;
    if (!slot->active && admit && slot->generation < UINT32_MAX) {
        slot->active = true;
        ++slot->generation;
    }
    return slot->active ? (ObjectHandle){index, slot->generation} : (ObjectHandle){0};
}

const char *network_connect(NetworkHost *host, Text address, unsigned port, size_t channels, uint32_t data,
                            ObjectHandle *result)
{
    ENetAddress endpoint;
    const char *failure = resolve_address(address, port, &endpoint);
    if (failure) {
        return failure;
    }
    ENetPeer *peer = enet_host_connect(host->transport, &endpoint, channels, data);
    if (!peer) {
        return "no ENet peer slots are available";
    }
    *result = identify_peer(host, peer, true);
    if (!result->generation) {
        enet_peer_reset(peer);
        return "ENet peer identity limit exceeded";
    }
    return NULL;
}

const char *network_poll(NetworkHost *host, unsigned wait_ms, NetworkEvent *event)
{
    *event = (NetworkEvent){0};
    ENetEvent received;
    int status = enet_host_service(host->transport, &received, wait_ms);
    if (status <= 0) {
        return status ? "ENet service failed" : NULL;
    }
    ObjectHandle id = identify_peer(host, received.peer, received.type == ENET_EVENT_TYPE_CONNECT);
    if (!id.generation) {
        if (received.type == ENET_EVENT_TYPE_RECEIVE) {
            enet_packet_destroy(received.packet);
        } else {
            enet_peer_reset(received.peer);
        }
        return NULL;
    }
    *event = (NetworkEvent){.peer = id, .data = received.data, .available = true};
    if (received.type == ENET_EVENT_TYPE_CONNECT) {
        event->kind = NET_CONNECTED;
    } else if (received.type == ENET_EVENT_TYPE_DISCONNECT) {
        event->kind = NET_DISCONNECTED;
        host->peers[id.index].active = false;
    } else {
        event->kind = NET_RECEIVED;
        event->channel = received.channelID;
        event->packet = received.packet;
        event->bytes = received.packet->data;
        event->size = received.packet->dataLength;
        event->reliable = (received.packet->flags & ENET_PACKET_FLAG_RELIABLE) != 0;
    }
    return NULL;
}

void network_release_event(NetworkEvent *event)
{
    if (event->packet) {
        enet_packet_destroy(event->packet);
    }
    *event = (NetworkEvent){0};
}

static void ENET_CALLBACK release_packet(ENetPacket *packet)
{
    PeerSlot *slot = packet->userData;
    slot->queued -= packet->dataLength;
}

static const char *send_packet(NetworkHost *host, ObjectHandle id, unsigned channel, const uint8_t *bytes, size_t size,
                                NetworkPacketKind kind, bool reliable, bool ordered)
{
    ENetPeer *peer = resolve_peer(host, id);
    if (!peer || peer->state != ENET_PEER_STATE_CONNECTED) {
        return "peer is not connected";
    }
    if (channel >= peer->channelCount) {
        return "channel is outside the negotiated range";
    }
    if (size > NETWORK_PAYLOAD_LIMIT) {
        return "packet payload exceeds 256 KiB";
    }
    if (reliable && !ordered) {
        return "reliable ENet packets use ordered channels";
    }
    size_t count = size + WIRE_HEADER;
    PeerSlot *slot = host->peers + id.index;
    if (count > PEER_QUEUE_LIMIT - slot->queued) {
        return "peer send queue exceeds 1 MiB";
    }
    enet_uint32 flags = reliable ? ENET_PACKET_FLAG_RELIABLE :
                        ordered ? ENET_PACKET_FLAG_UNRELIABLE_FRAGMENT : ENET_PACKET_FLAG_UNSEQUENCED;
    if (!ordered && count + sizeof(ENetProtocolHeader) + sizeof(ENetProtocolSendFragment) > peer->mtu) {
        return "unordered packets must fit in one datagram";
    }
    ENetPacket *packet = enet_packet_create(NULL, count, flags);
    if (!packet) {
        return "out of memory allocating ENet packet";
    }
    memcpy(packet->data, protocol_magic, sizeof protocol_magic);
    packet->data[sizeof protocol_magic] = (uint8_t)kind;
    if (size) {
        memcpy(packet->data + WIRE_HEADER, bytes, size);
    }
    if (enet_peer_send(peer, (enet_uint8)channel, packet) != 0) {
        enet_packet_destroy(packet);
        return "cannot queue ENet packet";
    }
    slot->queued += count;
    packet->userData = slot;
    packet->freeCallback = release_packet;
    return NULL;
}

const char *network_send(NetworkHost *host, ObjectHandle id, unsigned channel, const uint8_t *bytes, size_t size,
                         bool raw, bool reliable, bool ordered)
{
    return send_packet(host, id, channel, bytes, size, raw ? NETWORK_PACKET_BYTES : NETWORK_PACKET_JSON,
                       reliable, ordered);
}

const char *network_send_rpc(NetworkHost *host, ObjectHandle id, unsigned channel, const FileBytes *bytes)
{
    return send_packet(host, id, channel, bytes->data, bytes->count, NETWORK_PACKET_RPC, true, true);
}

const char *network_packet(const NetworkEvent *event, NetworkPacketKind *kind, const uint8_t **bytes, size_t *size)
{
    if (event->size < WIRE_HEADER || event->size > NETWORK_PAYLOAD_LIMIT + WIRE_HEADER ||
        memcmp(event->bytes, protocol_magic, sizeof protocol_magic) != 0) {
        return "invalid Blit packet header";
    }
    uint8_t type = event->bytes[sizeof protocol_magic];
    if (type != NETWORK_PACKET_BYTES && type != NETWORK_PACKET_JSON && type != NETWORK_PACKET_RPC) {
        return "unknown Blit packet encoding";
    }
    *kind = (NetworkPacketKind)type;
    *bytes = event->bytes + WIRE_HEADER;
    *size = event->size - WIRE_HEADER;
    return NULL;
}

static NetworkState network_state(ENetPeerState state)
{
    switch (state) {
    case ENET_PEER_STATE_CONNECTING: case ENET_PEER_STATE_ACKNOWLEDGING_CONNECT:
    case ENET_PEER_STATE_CONNECTION_PENDING: case ENET_PEER_STATE_CONNECTION_SUCCEEDED:
        return NET_STATE_CONNECTING;
    case ENET_PEER_STATE_CONNECTED:
        return NET_STATE_CONNECTED;
    case ENET_PEER_STATE_DISCONNECT_LATER: case ENET_PEER_STATE_DISCONNECTING: case ENET_PEER_STATE_ACKNOWLEDGING_DISCONNECT:
        return NET_STATE_DISCONNECTING;
    case ENET_PEER_STATE_DISCONNECTED: case ENET_PEER_STATE_ZOMBIE:
        return NET_STATE_DISCONNECTED;
    }
    return NET_STATE_DISCONNECTED;
}

const char *network_peer_info(const NetworkHost *host, ObjectHandle id, NetworkPeerInfo *result)
{
    const ENetPeer *peer = resolve_peer(host, id);
    if (!peer) {
        return "peer handle has expired";
    }
    *result = (NetworkPeerInfo){.port = peer->address.port, .channels = (unsigned)peer->channelCount,
                                .sent = peer->packetsSent, .lost = peer->packetsLost,
                                .latency = peer->roundTripTime / 1000.0,
                                .loss = (double)peer->packetLoss / (double)ENET_PEER_PACKET_LOSS_SCALE,
                                .connected = peer->state == ENET_PEER_STATE_CONNECTED, .state = network_state(peer->state)};
    return enet_address_get_host_ip(&peer->address, result->address, sizeof result->address) == 0 ?
        NULL : "cannot format peer address";
}

const char *network_disconnect(NetworkHost *host, ObjectHandle id, uint32_t reason, bool immediate)
{
    ENetPeer *peer = resolve_peer(host, id);
    if (!peer) {
        return "peer handle has expired";
    }
    if (immediate || peer->state == ENET_PEER_STATE_CONNECTING || peer->state == ENET_PEER_STATE_ACKNOWLEDGING_CONNECT) {
        enet_peer_disconnect_now(peer, reason);
        host->peers[id.index].active = false;
    } else if (peer->state == ENET_PEER_STATE_CONNECTED || peer->state == ENET_PEER_STATE_DISCONNECT_LATER) {
        enet_peer_disconnect_later(peer, reason);
    }
    return NULL;
}

const char *network_timeout(NetworkHost *host, ObjectHandle id, unsigned retries, unsigned minimum, unsigned maximum)
{
    ENetPeer *peer = resolve_peer(host, id);
    if (!peer) {
        return "peer handle has expired";
    }
    enet_peer_timeout(peer, retries, minimum, maximum);
    return NULL;
}
