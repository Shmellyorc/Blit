#include "network.h"

#include <enet/enet.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static bool raw_send(ENetPeer *peer, const void *data, size_t size)
{
    ENetPacket *packet = enet_packet_create(data, size, ENET_PACKET_FLAG_RELIABLE);
    if (!packet) {
        return false;
    }
    if (enet_peer_send(peer, 0, packet) != 0) {
        enet_packet_destroy(packet);
        return false;
    }
    return true;
}

static int rpc_wire(void)
{
    static const uint8_t request[] = {1, 1, 0x78, 0x56, 0x34, 0x12, 4, 3,
                                      'e', 'c', 'h', 'o', 3, 254, 255, 255, 255, 255, 255, 255, 255,
                                      5, 3, 'x', 0xc3, 0xa9, 6, 2, 0, 255};
    RpcMessage message = {.kind = RPC_REQUEST, .id = 0x12345678, .name = {"echo", 4}, .count = 3,
                          .fields = {{.value = {VALUE_INT, {.integer = -2}}},
                                     {.value = {VALUE_STRING, {.string = {"x\xc3\xa9", 3}}}},
                                     {.value = {VALUE_STRING, {.string = {"\0\xff", 2}}}, .bytes = true}}};
    FileBytes bytes;
    CHECK(!rpc_encode(&message, &bytes));
    CHECK(bytes.count == sizeof request && memcmp(bytes.data, request, sizeof request) == 0);
    free(bytes.data);
    RpcMessage parsed;
    CHECK(!rpc_decode(request, sizeof request, &parsed));
    CHECK(parsed.kind == message.kind && parsed.id == message.id && text_equal(parsed.name, message.name));
    CHECK(parsed.count == 3 && parsed.fields[0].value.as.integer == -2);
    CHECK(!parsed.fields[1].bytes && text_equal(value_string_text(parsed.fields[1].value), (Text){"x\xc3\xa9", 3}));
    CHECK(parsed.fields[2].bytes && text_equal(value_string_text(parsed.fields[2].value), (Text){"\0\xff", 2}));
    for (size_t size = 0; size < sizeof request; ++size) {
        CHECK(rpc_decode(request, size, &parsed));
    }

    static const struct {size_t offset; uint8_t byte;} corruptions[] = {
        {0, 2}, {1, 0}, {6, 65}, {7, RPC_ARGUMENT_LIMIT + 1}, {8, '/'}, {12, 99}, {22, 255}, {24, 0x00}, {27, 10},
    };
    uint8_t invalid[sizeof request + 1];
    for (size_t i = 0; i < sizeof corruptions / sizeof *corruptions; ++i) {
        memcpy(invalid, request, sizeof request);
        invalid[corruptions[i].offset] = corruptions[i].byte;
        CHECK(rpc_decode(invalid, sizeof request, &parsed));
    }
    memcpy(invalid, request, sizeof request);
    CHECK(rpc_decode(invalid, sizeof invalid, &parsed));
    CHECK(rpc_decode(invalid, RPC_MESSAGE_LIMIT + 1, &parsed));
    static const uint8_t no_request_id[] = {1, 1, 0, 0, 0, 0, 1, 0, 'f'};
    static const uint8_t nonfinite[] = {1, 3, 1, 0, 0, 0, 0, 1, 4, 0, 0, 0, 0, 0, 0, 0xf0, 0x7f};
    static const uint8_t error_without_text[] = {1, 4, 1, 0, 0, 0, 0, 1, 0};
    CHECK(rpc_decode(no_request_id, sizeof no_request_id, &parsed));
    CHECK(rpc_decode(nonfinite, sizeof nonfinite, &parsed));
    CHECK(rpc_decode(error_without_text, sizeof error_without_text, &parsed));
    return 0;
}

static int interoperate(void)
{
    NetworkHost *server;
    CHECK(!network_host_create(text_from_cstr("127.0.0.1"), 0, true, 1, 2, &server));
    ENetHost *client = enet_host_create(NULL, 1, 2, 0, 0);
    CHECK(client);
    ENetAddress endpoint = {.port = (enet_uint16)network_host_port(server)};
    CHECK(endpoint.port && enet_address_set_host_ip(&endpoint, "127.0.0.1") == 0);
    ENetPeer *remote = enet_host_connect(client, &endpoint, 2, 6071);
    CHECK(remote);

    ObjectHandle peer = {0};
    bool connected = false;
    enet_uint32 start = enet_time_get();
    while (!(connected && peer.generation)) {
        CHECK(enet_time_get() - start < 4000);
        ENetEvent wire;
        int serviced = enet_host_service(client, &wire, 1);
        CHECK(serviced >= 0);
        connected |= serviced > 0 && wire.type == ENET_EVENT_TYPE_CONNECT;
        NetworkEvent event;
        CHECK(!network_poll(server, 1, &event));
        if (event.available) {
            CHECK(event.kind == NET_CONNECTED && event.data == 6071);
            peer = event.peer;
            network_release_event(&event);
        }
    }
    CHECK(network_peer_alive(server, peer));
    ObjectHandle peers[NETWORK_PEER_LIMIT];
    CHECK(network_connected_peers(server, peers) == 1 && object_handle_equal(peers[0], peer));
    CHECK(!network_timeout(server, peer, 32, 1000, 5000));
    NetworkPeerInfo info;
    CHECK(!network_peer_info(server, peer, &info) && info.connected && info.channels == 2);
    CHECK(strcmp(info.address, "127.0.0.1") == 0);

    static const uint8_t unframed[] = {'H', 'e', 'l', 'l', 'o'};
    static const uint8_t unknown[] = {'B', 'N', 1, 8, 4};
    static const uint8_t message[] = {'B', 'N', 1, 1, 0, 127, 255};
    CHECK(raw_send(remote, unframed, sizeof unframed));
    CHECK(raw_send(remote, unknown, sizeof unknown));
    CHECK(raw_send(remote, message, sizeof message));
    enet_host_flush(client);
    for (unsigned i = 0; i < 3; ++i) {
        NetworkEvent event;
        do {
            CHECK(enet_time_get() - start < 4000);
            CHECK(!network_poll(server, 1, &event));
        } while (!event.available);
        CHECK(event.kind == NET_RECEIVED && event.reliable && event.channel == 0);
        NetworkPacketKind kind;
        const uint8_t *payload;
        size_t size;
        const char *failure = network_packet(&event, &kind, &payload, &size);
        if (i == 0) {
            CHECK(failure && strcmp(failure, "invalid Blit packet header") == 0);
        } else if (i == 1) {
            CHECK(failure && strcmp(failure, "unknown Blit packet encoding") == 0);
        } else {
            CHECK(!failure && kind == NETWORK_PACKET_BYTES && size == 3 && memcmp(payload, message + 4, 3) == 0);
        }
        network_release_event(&event);
    }

    uint8_t *payload = malloc(NETWORK_PAYLOAD_LIMIT + 1);
    CHECK(payload);
    for (size_t i = 0; i < NETWORK_PAYLOAD_LIMIT + 1; ++i) {
        payload[i] = (uint8_t)(i * 131 + i / 31);
    }
    CHECK(network_send(server, peer, 2, payload, 1, true, true, true));
    CHECK(network_send(server, peer, 1, payload, NETWORK_PAYLOAD_LIMIT + 1, true, true, true));
    CHECK(network_send(server, peer, 1, payload, NETWORK_PAYLOAD_LIMIT, true, false, false));
    CHECK(!network_send(server, peer, 1, payload, NETWORK_PAYLOAD_LIMIT, true, true, true));
    network_flush(server);
    bool received = false;
    start = enet_time_get();
    while (!received) {
        CHECK(enet_time_get() - start < 5000);
        ENetEvent wire;
        int serviced = enet_host_service(client, &wire, 1);
        CHECK(serviced >= 0);
        if (serviced > 0) {
            CHECK(wire.type == ENET_EVENT_TYPE_RECEIVE && wire.channelID == 1);
            CHECK(wire.packet->dataLength == NETWORK_PAYLOAD_LIMIT + 4);
            CHECK(memcmp(wire.packet->data, message, 4) == 0);
            CHECK(memcmp(wire.packet->data + 4, payload, NETWORK_PAYLOAD_LIMIT) == 0);
            enet_packet_destroy(wire.packet);
            received = true;
        }
        NetworkEvent event;
        CHECK(!network_poll(server, 1, &event));
        CHECK(!event.available);
    }
    free(payload);
    CHECK(!network_disconnect(server, peer, 3, true));
    CHECK(!network_peer_alive(server, peer));
    CHECK(!network_connected_peers(server, peers));
    enet_host_destroy(client);
    network_host_destroy(server);
    return 0;
}

static int time_out(void)
{
    ENetSocket sink = enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM);
    CHECK(sink != ENET_SOCKET_NULL);
    ENetAddress bound = {0};
    CHECK(enet_address_set_host_ip(&bound, "127.0.0.1") == 0);
    CHECK(enet_socket_bind(sink, &bound) == 0 && enet_socket_get_address(sink, &bound) == 0);
    NetworkHost *client;
    CHECK(!network_host_create((Text){0}, 0, false, 1, 2, &client));
    CHECK(network_host_port(client) > 0);
    ObjectHandle peer;
    CHECK(!network_connect(client, text_from_cstr("127.0.0.1"), bound.port, 2, 0, &peer));
    CHECK(!network_timeout(client, peer, 2, 20, 100));
    enet_uint32 start = enet_time_get();
    NetworkEvent event;
    do {
        CHECK(enet_time_get() - start < 3000);
        CHECK(!network_poll(client, 5, &event));
    } while (!event.available);
    CHECK(event.kind == NET_DISCONNECTED && object_handle_equal(event.peer, peer));
    CHECK(!network_peer_alive(client, peer));
    network_release_event(&event);
    network_host_destroy(client);
    enet_socket_destroy(sink);
    return 0;
}

int main(void)
{
    CHECK(network_start());
    int rc = rpc_wire();
    if (!rc) {
        rc = interoperate();
    }
    if (!rc) {
        rc = time_out();
    }
    network_stop();
    if (!rc) {
        puts("independent ENet wire, fragmentation and timeout verified");
    }
    return rc;
}
