#ifndef BLIT_NETWORK_H
#define BLIT_NETWORK_H

#include "value.h"
#include "network_rpc.h"

typedef struct NetworkHost NetworkHost;

typedef enum {
    NET_CONNECTED, NET_DISCONNECTED, NET_RECEIVED, NET_REJECTED, NET_EVENT_COUNT,
} NetworkEventKind;

typedef enum {
    NET_STATE_CONNECTING, NET_STATE_CONNECTED, NET_STATE_DISCONNECTING, NET_STATE_DISCONNECTED, NET_STATE_COUNT,
} NetworkState;

typedef enum { NETWORK_PACKET_BYTES = 1, NETWORK_PACKET_JSON = 2, NETWORK_PACKET_RPC = 3 } NetworkPacketKind;

typedef struct {
    NetworkEventKind kind;
    ObjectHandle peer;
    unsigned channel;
    uint32_t data;
    bool reliable;
    bool available;
    void *packet;
    const uint8_t *bytes;
    size_t size;
} NetworkEvent;

typedef struct {
    char address[64];
    unsigned port;
    unsigned channels;
    unsigned sent;
    unsigned lost;
    double latency;
    double loss;
    bool connected;
    NetworkState state;
} NetworkPeerInfo;

enum { NETWORK_PEER_LIMIT = 128, NETWORK_CHANNEL_LIMIT = 32 };
#define NETWORK_PAYLOAD_LIMIT ((size_t)256 * 1024)

bool network_start(void);
void network_stop(void);
const char *network_host_create(Text address, unsigned port, bool listen, size_t peers, size_t channels,
                                NetworkHost **result);
void network_host_destroy(NetworkHost *host);
unsigned network_host_port(const NetworkHost *host);
ObjectHandle network_signal(const NetworkHost *host, NetworkEventKind kind);
void network_set_signal(NetworkHost *host, NetworkEventKind kind, ObjectHandle signal);
bool network_begin_poll(NetworkHost *host);
void network_end_poll(NetworkHost *host);
void network_flush(NetworkHost *host);
const char *network_connect(NetworkHost *host, Text address, unsigned port, size_t channels, uint32_t data,
                            ObjectHandle *result);
const char *network_poll(NetworkHost *host, unsigned wait_ms, NetworkEvent *event);
void network_release_event(NetworkEvent *event);
const char *network_send(NetworkHost *host, ObjectHandle id, unsigned channel, const uint8_t *bytes, size_t size,
                         bool raw, bool reliable, bool ordered);
const char *network_packet(const NetworkEvent *event, NetworkPacketKind *kind, const uint8_t **bytes, size_t *size);
const char *network_send_rpc(NetworkHost *host, ObjectHandle id, unsigned channel, const FileBytes *bytes);
RpcRegistry *network_rpc_registry(NetworkHost *host);
size_t network_connected_peers(const NetworkHost *host, ObjectHandle *result);
bool network_peer_alive(const NetworkHost *host, ObjectHandle id);
const char *network_peer_info(const NetworkHost *host, ObjectHandle id, NetworkPeerInfo *result);
const char *network_disconnect(NetworkHost *host, ObjectHandle id, uint32_t reason, bool immediate);
const char *network_timeout(NetworkHost *host, ObjectHandle id, unsigned retries, unsigned minimum, unsigned maximum);

#endif
