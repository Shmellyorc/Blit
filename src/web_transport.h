#ifndef BLIT_WEB_TRANSPORT_H
#define BLIT_WEB_TRANSPORT_H

#include "source.h"

typedef struct WebRuntime WebRuntime;
typedef struct WebTransfer WebTransfer;

typedef enum { HTTP_GET, HTTP_HEAD, HTTP_POST, HTTP_PUT, HTTP_PATCH, HTTP_DELETE, HTTP_OPTIONS, HTTP_METHOD_COUNT } HttpMethod;
typedef enum { WS_CONNECTING, WS_OPEN, WS_CLOSING, WS_CLOSED, WS_STATE_COUNT } WebSocketState;

typedef struct {
    Text name;
    Text value;
} WebHeader;

typedef struct {
    Text url;
    HttpMethod method;
    Text body;
    Text certificate;
    const WebHeader *headers;
    size_t header_count;
    size_t limit;
    long timeout_ms;
    long redirects;
} WebOptions;

typedef struct {
    bool available;
    long status;
    Text url;
    Text body;
    Text headers;
} WebResponse;

typedef enum { WEB_TEXT, WEB_BINARY, WEB_CLOSE, WEB_MESSAGE_KIND_COUNT } WebMessageKind;

typedef struct {
    Text data;
    WebMessageKind kind;
    unsigned code;
    bool available;
} WebMessage;

#define WEB_BODY_LIMIT ((size_t)8 * 1024 * 1024)
#define WEB_OUTBOUND_LIMIT ((size_t)1024 * 1024)
enum { WEB_HEADER_LIMIT = 64, WEB_CLOSE_REASON_LIMIT = 123 };

const char *web_runtime_create(WebRuntime **result);
void web_runtime_destroy(WebRuntime *runtime);
const char *web_http_start(WebRuntime *runtime, const WebOptions *options, WebTransfer **result);
const char *web_http_poll(WebTransfer *transfer, WebResponse *response);
void web_http_cancel(WebTransfer *transfer);
const char *web_socket_open(WebRuntime *runtime, const WebOptions *options, WebTransfer **result);
const char *web_socket_status(WebTransfer *transfer, WebSocketState *status);
const char *web_socket_send(WebTransfer *transfer, Text data, bool binary, bool *queued);
const char *web_socket_receive(WebTransfer *transfer, WebMessage *message);
const char *web_socket_close(WebTransfer *transfer, unsigned code, Text reason);
void web_transfer_destroy(WebTransfer *transfer);

#endif
