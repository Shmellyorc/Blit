#include "web_transport.h"
#include "file_system.h"

#include <stdlib.h>
#include <string.h>

enum { WEB_WORK_LIMIT = 128 };
enum { BROWSER_BODY, BROWSER_HEADERS, BROWSER_URL, BROWSER_ERROR };

struct WebRuntime {
    size_t count;
};

struct WebTransfer {
    WebRuntime *runtime;
    FileBytes parts[3];
    char error[256];
    bool response_cached;
};

extern void blit_web_create(WebTransfer *transfer);
extern void blit_web_destroy(WebTransfer *transfer);
extern bool blit_web_header(WebTransfer *transfer, const char *name, size_t name_size,
                            const char *value, size_t value_size);
extern bool blit_web_http(WebTransfer *transfer, const char *url, size_t url_size, HttpMethod method,
                          const char *body, size_t body_size, size_t limit, long timeout);
extern int blit_web_http_status(WebTransfer *transfer);
extern void blit_web_cancel(WebTransfer *transfer);
extern bool blit_web_socket(WebTransfer *transfer, const char *url, size_t url_size, size_t limit, long timeout);
extern WebSocketState blit_web_socket_state(WebTransfer *transfer);
extern int blit_web_socket_write(WebTransfer *transfer, const char *data, size_t size, bool binary);
extern unsigned blit_web_message_kind(WebTransfer *transfer);
extern unsigned blit_web_message_code(WebTransfer *transfer);
extern void blit_web_message_pop(WebTransfer *transfer);
extern bool blit_web_socket_end(WebTransfer *transfer, unsigned code, const char *reason, size_t size);
extern size_t blit_web_size(WebTransfer *transfer, unsigned field);
extern void blit_web_copy(WebTransfer *transfer, unsigned field, void *destination, size_t size);

const char *web_runtime_create(WebRuntime **result)
{
    *result = calloc(1, sizeof **result);
    return *result ? NULL : "cannot initialize browser web transfers";
}

void web_runtime_destroy(WebRuntime *runtime)
{
    free(runtime);
}

void web_transfer_destroy(WebTransfer *transfer)
{
    if (transfer) {
        blit_web_destroy(transfer);
        for (size_t i = 0; i < sizeof transfer->parts / sizeof *transfer->parts; ++i) {
            free(transfer->parts[i].data);
        }
        --transfer->runtime->count;
        free(transfer);
    }
}

static const char *browser_error(WebTransfer *transfer)
{
    size_t size = blit_web_size(transfer, BROWSER_ERROR);
    if (!size) {
        return NULL;
    }
    if (size >= sizeof transfer->error) {
        size = sizeof transfer->error - 1;
    }
    blit_web_copy(transfer, BROWSER_ERROR, transfer->error, size);
    transfer->error[size] = '\0';
    return transfer->error;
}

static bool copy_part(WebTransfer *transfer, unsigned field)
{
    FileBytes *part = &transfer->parts[field];
    size_t size = blit_web_size(transfer, field);
    if (size) {
        if (!reserve(&part->data, &part->capacity, size, 1)) {
            return false;
        }
        blit_web_copy(transfer, field, part->data, size);
    }
    part->count = size;
    return true;
}

static Text part_text(const WebTransfer *transfer, unsigned field)
{
    FileBytes part = transfer->parts[field];
    return (Text){part.count ? (const char *)part.data : "", part.count};
}

static const char *start_transfer(WebRuntime *runtime, const WebOptions *options, WebTransfer **result)
{
    if (runtime->count >= WEB_WORK_LIMIT) {
        return "web handle limit exceeded";
    }
    if (!options->url.length || options->url.length > 8192 || memchr(options->url.data, 0, options->url.length)) {
        return "web URL must contain 1..8192 bytes";
    }
    if (options->certificate.length) {
        return "browser TLS uses the browser's trust store";
    }
    WebTransfer *transfer = calloc(1, sizeof *transfer);
    if (!transfer) {
        return "out of memory starting web transfer";
    }
    transfer->runtime = runtime;
    ++runtime->count;
    blit_web_create(transfer);
    *result = transfer;
    return NULL;
}

const char *web_http_start(WebRuntime *runtime, const WebOptions *options, WebTransfer **result)
{
    if (options->redirects) {
        return "the browser HTTP transport cannot apply a custom redirect limit";
    }
    if ((options->method == HTTP_GET || options->method == HTTP_HEAD) && options->body.length) {
        return "browser HTTP GET and HEAD requests do not accept a body";
    }
    WebTransfer *transfer;
    const char *failure = start_transfer(runtime, options, &transfer);
    if (failure) {
        return failure;
    }
    size_t header_bytes = 0;
    for (size_t i = 0; i < options->header_count; ++i) {
        WebHeader header = options->headers[i];
        if (!header.name.length || header.name.length > 128 || header.value.length > 8192) {
            failure = "invalid web header size";
            break;
        }
        header_bytes += header.name.length + header.value.length + 2;
        if (header_bytes > 16384) {
            failure = "request headers exceed 16 KiB";
            break;
        }
        if (!blit_web_header(transfer, header.name.data, header.name.length, header.value.data, header.value.length)) {
            failure = "invalid or browser-managed web header";
            break;
        }
    }
    if (!failure && !blit_web_http(transfer, options->url.data, options->url.length, options->method,
                                   options->body.data, options->body.length, options->limit, options->timeout_ms)) {
        failure = "browser HTTP requires a valid HTTP or HTTPS URL";
    }
    if (failure) {
        web_transfer_destroy(transfer);
    } else {
        *result = transfer;
    }
    return failure;
}

const char *web_http_poll(WebTransfer *transfer, WebResponse *response)
{
    *response = (WebResponse){0};
    const char *failure = browser_error(transfer);
    int status = blit_web_http_status(transfer);
    if (failure || !status) {
        return failure;
    }
    if (!transfer->response_cached) {
        if (!copy_part(transfer, BROWSER_BODY) || !copy_part(transfer, BROWSER_HEADERS) ||
            !copy_part(transfer, BROWSER_URL)) {
            return "out of memory reading web response";
        }
        transfer->response_cached = true;
    }
    *response = (WebResponse){
        .available = true, .status = status,
        .body = part_text(transfer, BROWSER_BODY), .headers = part_text(transfer, BROWSER_HEADERS),
        .url = part_text(transfer, BROWSER_URL),
    };
    return NULL;
}

void web_http_cancel(WebTransfer *transfer)
{
    blit_web_cancel(transfer);
}

const char *web_socket_open(WebRuntime *runtime, const WebOptions *options, WebTransfer **result)
{
    if (options->header_count) {
        return "the browser WebSocket API cannot set handshake headers";
    }
    WebTransfer *transfer;
    const char *failure = start_transfer(runtime, options, &transfer);
    if (!failure) {
        if (blit_web_socket(transfer, options->url.data, options->url.length, options->limit, options->timeout_ms)) {
            *result = transfer;
        } else {
            web_transfer_destroy(transfer);
            failure = "browser WebSocket requires a valid WS or WSS URL allowed by this page";
        }
    }
    return failure;
}

const char *web_socket_status(WebTransfer *transfer, WebSocketState *status)
{
    if (status) {
        *status = blit_web_socket_state(transfer);
    }
    return browser_error(transfer);
}

const char *web_socket_send(WebTransfer *transfer, Text data, bool binary, bool *queued)
{
    *queued = false;
    if (data.length > WEB_OUTBOUND_LIMIT) {
        return "WebSocket message exceeds 1 MiB";
    }
    const char *failure = browser_error(transfer);
    if (failure) {
        return failure;
    }
    int sent = blit_web_socket_write(transfer, data.data, data.length, binary);
    if (sent < 0) {
        return "cannot send browser WebSocket message (closed or invalid UTF-8)";
    }
    *queued = sent != 0;
    return NULL;
}

const char *web_socket_receive(WebTransfer *transfer, WebMessage *message)
{
    *message = (WebMessage){0};
    unsigned kind = blit_web_message_kind(transfer);
    if (!kind) {
        return browser_error(transfer);
    }
    if (kind > WEB_MESSAGE_KIND_COUNT || !copy_part(transfer, BROWSER_BODY)) {
        return "could not read browser WebSocket message";
    }
    *message = (WebMessage){
        .data = part_text(transfer, BROWSER_BODY), .kind = (WebMessageKind)(kind - 1),
        .code = blit_web_message_code(transfer), .available = true,
    };
    blit_web_message_pop(transfer);
    return NULL;
}

const char *web_socket_close(WebTransfer *transfer, unsigned code, Text reason)
{
    if ((code != 1000 && (code < 3000 || code > 4999)) || reason.length > WEB_CLOSE_REASON_LIMIT) {
        return "browser WebSocket close requires code 1000 or 3000..4999 and a UTF-8 reason of up to 123 bytes";
    }
    return blit_web_socket_end(transfer, code, reason.data, reason.length) ? NULL :
           "invalid browser WebSocket close reason or state";
}
