#ifndef BLIT_SOCKET_TRANSPORT_H
#define BLIT_SOCKET_TRANSPORT_H

#include "source.h"

typedef struct InternetSocket InternetSocket;
typedef enum { TCP_CONNECTING, TCP_CONNECTED, TCP_STATE_COUNT } TcpState;

typedef struct {
    char address[128];
    unsigned port;
} InternetAddress;

typedef struct {
    const uint8_t *bytes;
    size_t size;
    InternetAddress address;
    bool available;
} InternetDatagram;

#define INTERNET_UDP_CAPACITY ((size_t)65535)
#define INTERNET_IO_LIMIT ((size_t)1024 * 1024)

bool internet_start(void);
void internet_stop(void);
void internet_close(InternetSocket *socket);
const char *internet_listen(Text address, unsigned port, int backlog, InternetSocket **result);
const char *internet_connect(Text address, unsigned port, uint64_t timeout, InternetSocket **result);
const char *internet_accept(InternetSocket *server, InternetSocket **result);
const char *internet_tcp_status(InternetSocket *stream, bool *connected);
const char *internet_tcp_send(InternetSocket *stream, const uint8_t *bytes, size_t size, size_t *sent);
const char *internet_tcp_receive(InternetSocket *stream, uint8_t *bytes, size_t capacity, size_t *received, bool *available);
const char *internet_tcp_shutdown(InternetSocket *stream, bool reading, bool writing);
const char *internet_udp_bind(Text address, unsigned port, InternetSocket **result);
const char *internet_udp_send(InternetSocket *socket, Text address, unsigned port, const uint8_t *bytes,
                              size_t size, bool *sent);
const char *internet_udp_receive(InternetSocket *socket, InternetDatagram *result);
const char *internet_address(InternetSocket *socket, bool remote, InternetAddress *result);

#endif
