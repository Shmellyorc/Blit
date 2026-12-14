#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "socket_transport.h"
#include "runtime_clock.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET NativeSocket;
typedef int NativeLength;
typedef int NativeCount;
typedef int NativeSize;
#define INVALID_NATIVE INVALID_SOCKET
#define NATIVE_READ SD_RECEIVE
#define NATIVE_WRITE SD_SEND
#define NATIVE_BOTH SD_BOTH
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int NativeSocket;
typedef socklen_t NativeLength;
typedef ssize_t NativeCount;
typedef size_t NativeSize;
#define INVALID_NATIVE (-1)
#define NATIVE_READ SHUT_RD
#define NATIVE_WRITE SHUT_WR
#define NATIVE_BOTH SHUT_RDWR
#endif

#include <stdlib.h>
#include <string.h>

typedef enum { TCP_LISTENER, TCP_STREAM, UDP_SOCKET } SocketKind;
typedef enum { CONNECTION_PENDING, CONNECTION_READY, CONNECTION_FAILED, CONNECTION_EXPIRED } Connection;

struct InternetSocket {
    NativeSocket fd;
    SocketKind kind;
    Connection connection;
    int family;
    struct addrinfo *addresses;
    const struct addrinfo *candidate;
    uint64_t deadline;
    uint64_t candidate_deadline;
    uint8_t *datagram;
    bool eof;
};

bool internet_start(void)
{
#ifdef _WIN32
    WSADATA version;
    return WSAStartup(MAKEWORD(2, 2), &version) == 0;
#else
    return true;
#endif
}

void internet_stop(void)
{
#ifdef _WIN32
    WSACleanup();
#endif
}

static int socket_error(void)
{
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

static bool would_wait(int failure)
{
#ifdef _WIN32
    return failure == WSAEWOULDBLOCK || failure == WSAEINPROGRESS || failure == WSAEALREADY || failure == WSAEINTR;
#else
    return failure == EAGAIN || failure == EWOULDBLOCK || failure == EINPROGRESS || failure == EALREADY || failure == EINTR;
#endif
}

static void close_fd(NativeSocket fd)
{
    if (fd != INVALID_NATIVE) {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
    }
}

static bool nonblocking(NativeSocket fd)
{
#ifdef _WIN32
    u_long enabled = 1;
    return SetHandleInformation((HANDLE)fd, HANDLE_FLAG_INHERIT, 0) && ioctlsocket(fd, (long)FIONBIO, &enabled) == 0;
#else
    int status = fcntl(fd, F_GETFL);
    int descriptor = fcntl(fd, F_GETFD);
    if (status < 0 || descriptor < 0 || fcntl(fd, F_SETFL, status | O_NONBLOCK) != 0 ||
        fcntl(fd, F_SETFD, descriptor | FD_CLOEXEC) != 0) {
        return false;
    }
#ifdef SO_NOSIGPIPE
    int enabled = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof enabled) != 0) {
        return false;
    }
#endif
    return true;
#endif
}

static int send_flags(void)
{
#ifdef MSG_NOSIGNAL
    return MSG_NOSIGNAL;
#else
    return 0;
#endif
}

static NativeSocket open_fd(const struct addrinfo *address)
{
    NativeSocket fd = socket(address->ai_family, address->ai_socktype, address->ai_protocol);
    if (fd != INVALID_NATIVE && !nonblocking(fd)) {
        close_fd(fd);
        fd = INVALID_NATIVE;
    }
    return fd;
}

static const char *address_list(Text address, unsigned port, int type, int family, bool bind, struct addrinfo **result)
{
    if (!address.length || address.length > 255 || memchr(address.data, '\0', address.length)) {
        return "address must contain 1..255 bytes";
    }
    char host[256], service[8];
    memcpy(host, address.data, address.length);
    host[address.length] = '\0';
    snprintf(service, sizeof service, "%u", port);
    bool wildcard = bind && address.length == 1 && address.data[0] == '*';
    struct addrinfo hints = {.ai_family = family, .ai_socktype = type, .ai_flags = bind ? AI_PASSIVE : 0};
    return getaddrinfo(wildcard ? NULL : host, service, &hints, result) == 0 ? NULL : "cannot resolve socket address";
}

static const char *describe_address(const struct sockaddr *address, NativeLength length, InternetAddress *result)
{
    char service[8];
    if (getnameinfo(address, length, result->address, sizeof result->address, service, sizeof service,
                    NI_NUMERICHOST | NI_NUMERICSERV) != 0) {
        return "cannot read socket address";
    }
    result->port = (unsigned)strtoul(service, NULL, 10);
    return NULL;
}

static const char *own_fd(NativeSocket fd, SocketKind kind, int family, InternetSocket **result)
{
    InternetSocket *socket = calloc(1, sizeof *socket);
    if (!socket) {
        close_fd(fd);
        return "out of memory storing socket";
    }
    socket->fd = fd;
    socket->kind = kind;
    socket->family = family;
    socket->connection = CONNECTION_READY;
    *result = socket;
    return NULL;
}

static void clear_candidates(InternetSocket *socket)
{
    if (socket->addresses) {
        freeaddrinfo(socket->addresses);
        socket->addresses = NULL;
        socket->candidate = NULL;
    }
}

void internet_close(InternetSocket *socket)
{
    if (socket) {
        close_fd(socket->fd);
        clear_candidates(socket);
        free(socket->datagram);
        free(socket);
    }
}

static const char *bound_socket(Text address, unsigned port, SocketKind kind, int backlog, InternetSocket **result)
{
    bool listen_tcp = kind == TCP_LISTENER;
    struct addrinfo *list;
    const char *failure = address_list(address, port, listen_tcp ? SOCK_STREAM : SOCK_DGRAM, AF_UNSPEC, true, &list);
    if (failure) {
        return failure;
    }
    NativeSocket fd = INVALID_NATIVE;
    int family = AF_UNSPEC;
    for (const struct addrinfo *item = list; item; item = item->ai_next) {
        fd = open_fd(item);
        if (fd == INVALID_NATIVE) {
            continue;
        }
        int enabled = 1;
        if (listen_tcp) {
#ifdef _WIN32
            setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&enabled, sizeof enabled);
#else
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof enabled);
#endif
        }
        if (item->ai_family == AF_INET6) {
            setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&enabled, sizeof enabled);
        }
        if (bind(fd, item->ai_addr, (NativeLength)item->ai_addrlen) == 0 &&
            (!listen_tcp || listen(fd, backlog) == 0)) {
            family = item->ai_family;
            break;
        }
        close_fd(fd);
        fd = INVALID_NATIVE;
    }
    freeaddrinfo(list);
    return fd == INVALID_NATIVE ? "cannot bind socket" : own_fd(fd, kind, family, result);
}

const char *internet_listen(Text address, unsigned port, int backlog, InternetSocket **result)
{
    return bound_socket(address, port, TCP_LISTENER, backlog, result);
}

const char *internet_udp_bind(Text address, unsigned port, InternetSocket **result)
{
    return bound_socket(address, port, UDP_SOCKET, 0, result);
}

static void try_candidates(InternetSocket *stream, uint64_t now)
{
    close_fd(stream->fd);
    stream->fd = INVALID_NATIVE;
    while (stream->candidate) {
        const struct addrinfo *address = stream->candidate;
        stream->candidate = address->ai_next;
        NativeSocket fd = open_fd(address);
        if (fd == INVALID_NATIVE) {
            continue;
        }
        int status = connect(fd, address->ai_addr, (NativeLength)address->ai_addrlen);
        if (!status || would_wait(socket_error())) {
            stream->fd = fd;
            stream->family = address->ai_family;
            stream->connection = status ? CONNECTION_PENDING : CONNECTION_READY;
            stream->candidate_deadline = stream->deadline;
            if (status && stream->candidate && now < stream->deadline) {
                /* Leave time to try other addresses if this one never becomes ready. */
                uint64_t allowance = (stream->deadline - now) / 2;
                uint64_t stagger = UINT64_C(250000000);
                stream->candidate_deadline = now + (allowance < stagger ? allowance : stagger);
            }
            if (!status) {
                clear_candidates(stream);
            }
            return;
        }
        close_fd(fd);
    }
    stream->connection = CONNECTION_FAILED;
    clear_candidates(stream);
}

const char *internet_connect(Text address, unsigned port, uint64_t timeout, InternetSocket **result)
{
    struct addrinfo *list;
    const char *failure = address_list(address, port, SOCK_STREAM, AF_UNSPEC, false, &list);
    if (failure) {
        return failure;
    }
    uint64_t now;
    if (!runtime_clock_now(&now) || timeout > UINT64_MAX - now) {
        freeaddrinfo(list);
        return "cannot read connection deadline";
    }
    InternetSocket *stream;
    failure = own_fd(INVALID_NATIVE, TCP_STREAM, AF_UNSPEC, &stream);
    if (failure) {
        freeaddrinfo(list);
        return failure;
    }
    stream->addresses = list;
    stream->candidate = list;
    stream->deadline = now + timeout;
    try_candidates(stream, now);
    if (stream->connection == CONNECTION_FAILED) {
        internet_close(stream);
        return "TCP connection failed";
    }
    *result = stream;
    return NULL;
}

static int fd_poll(NativeSocket fd, bool writing)
{
#ifdef _WIN32
    fd_set sockets, errors;
    FD_ZERO(&sockets);
    FD_SET(fd, &sockets);
    FD_ZERO(&errors);
    FD_SET(fd, &errors);
    TIMEVAL instant = {0};
    return select(0, writing ? NULL : &sockets, writing ? &sockets : NULL, &errors, &instant);
#else
    struct pollfd socket = {.fd = fd, .events = writing ? POLLOUT : POLLIN};
    return poll(&socket, 1, 0);
#endif
}

const char *internet_tcp_status(InternetSocket *stream, bool *connected)
{
    *connected = false;
    if (stream->kind != TCP_STREAM) {
        return "expected a TCP connection";
    }
    while (stream->connection == CONNECTION_PENDING) {
        uint64_t now;
        if (!runtime_clock_now(&now)) {
            return "cannot read connection deadline";
        }
        int ready = fd_poll(stream->fd, true);
        if (ready < 0 && !would_wait(socket_error())) {
            return "cannot poll TCP connection";
        }
        if (ready > 0) {
            int code;
            NativeLength size = sizeof code;
            if (getsockopt(stream->fd, SOL_SOCKET, SO_ERROR, (char *)&code, &size) == 0 && code == 0) {
                stream->connection = CONNECTION_READY;
                clear_candidates(stream);
                break;
            }
        }
        if (now >= stream->deadline) {
            stream->connection = CONNECTION_EXPIRED;
            clear_candidates(stream);
            close_fd(stream->fd);
            stream->fd = INVALID_NATIVE;
            break;
        }
        if (ready <= 0 && now < stream->candidate_deadline) {
            break;
        }
        try_candidates(stream, now);
    }
    switch (stream->connection) {
    case CONNECTION_READY: *connected = true; return NULL;
    case CONNECTION_PENDING: return NULL;
    case CONNECTION_EXPIRED: return "TCP connection timed out";
    case CONNECTION_FAILED: return "TCP connection failed";
    }
    return "invalid TCP connection state";
}

const char *internet_accept(InternetSocket *server, InternetSocket **result)
{
    *result = NULL;
    if (server->kind != TCP_LISTENER) {
        return "expected a TCP listener";
    }
    NativeSocket fd = accept(server->fd, NULL, NULL);
    if (fd == INVALID_NATIVE) {
        return would_wait(socket_error()) ? NULL : "cannot accept TCP connection";
    }
    if (!nonblocking(fd)) {
        close_fd(fd);
        return "cannot configure accepted TCP socket";
    }
    return own_fd(fd, TCP_STREAM, server->family, result);
}

const char *internet_tcp_send(InternetSocket *stream, const uint8_t *bytes, size_t size, size_t *sent)
{
    *sent = 0;
    bool connected;
    const char *failure = internet_tcp_status(stream, &connected);
    if (failure || !connected || !size) {
        return failure;
    }
    NativeCount count = send(stream->fd, (const char *)bytes, (NativeSize)size, send_flags());
    if (count < 0) {
        return would_wait(socket_error()) ? NULL : "cannot send TCP bytes";
    }
    *sent = (size_t)count;
    return NULL;
}

const char *internet_tcp_receive(InternetSocket *stream, uint8_t *bytes, size_t capacity, size_t *received, bool *available)
{
    *available = false;
    *received = 0;
    bool connected;
    const char *failure = internet_tcp_status(stream, &connected);
    if (failure || !connected) {
        return failure;
    }
    if (stream->eof) {
        *available = true;
        return NULL;
    }
    NativeCount count = recv(stream->fd, (char *)bytes, (NativeSize)capacity, 0);
    if (count < 0) {
        return would_wait(socket_error()) ? NULL : "cannot receive TCP bytes";
    }
    stream->eof = count == 0;
    *available = true;
    *received = (size_t)count;
    return NULL;
}

const char *internet_tcp_shutdown(InternetSocket *stream, bool reading, bool writing)
{
    bool connected;
    const char *failure = internet_tcp_status(stream, &connected);
    if (failure || !connected) {
        return failure ? failure : "TCP connection is still pending";
    }
    int how = reading && writing ? NATIVE_BOTH : reading ? NATIVE_READ : NATIVE_WRITE;
    return shutdown(stream->fd, how) == 0 ? NULL : "cannot shut down TCP connection";
}

const char *internet_udp_send(InternetSocket *socket, Text address, unsigned port, const uint8_t *bytes,
                              size_t size, bool *sent)
{
    *sent = false;
    if (socket->kind != UDP_SOCKET) {
        return "expected a UDP socket";
    }
    struct addrinfo *list;
    const char *failure = address_list(address, port, SOCK_DGRAM, socket->family, false, &list);
    if (failure) {
        return failure;
    }
    const char *payload = size ? (const char *)bytes : "";
    failure = "cannot send UDP datagram";
    for (const struct addrinfo *item = list; item; item = item->ai_next) {
        NativeCount count = sendto(socket->fd, payload, (NativeSize)size, send_flags(), item->ai_addr,
                                   (NativeLength)item->ai_addrlen);
        if (count >= 0 || would_wait(socket_error())) {
            *sent = count >= 0;
            failure = NULL;
            break;
        }
    }
    freeaddrinfo(list);
    return failure;
}

const char *internet_udp_receive(InternetSocket *socket, InternetDatagram *result)
{
    *result = (InternetDatagram){0};
    if (socket->kind != UDP_SOCKET) {
        return "expected a UDP socket";
    }
    if (!socket->datagram) {
        socket->datagram = malloc(INTERNET_UDP_CAPACITY);
        if (!socket->datagram) {
            return "out of memory receiving UDP datagram";
        }
    }
    struct sockaddr_storage address;
    NativeLength length = sizeof address;
    NativeCount count = recvfrom(socket->fd, (char *)socket->datagram, (NativeSize)INTERNET_UDP_CAPACITY, 0,
                                 (struct sockaddr *)&address, &length);
    if (count < 0) {
        return would_wait(socket_error()) ? NULL : "cannot receive UDP datagram";
    }
    result->bytes = socket->datagram;
    result->size = (size_t)count;
    result->available = true;
    return describe_address((const struct sockaddr *)&address, length, &result->address);
}

const char *internet_address(InternetSocket *socket, bool remote, InternetAddress *result)
{
    struct sockaddr_storage address;
    NativeLength length = sizeof address;
    int status = remote ? getpeername(socket->fd, (struct sockaddr *)&address, &length) :
                          getsockname(socket->fd, (struct sockaddr *)&address, &length);
    return status == 0 ? describe_address((const struct sockaddr *)&address, length, result) :
                         "socket address is unavailable";
}
