#include "web_transport.h"
#include "file_system.h"
#include "runtime_clock.h"

#include <curl/curl.h>

#include <stdlib.h>
#include <string.h>

enum { WEB_WORK_LIMIT = 128, WEB_HEADERS_SIZE = 65536, WEB_SOCKET_READ_BATCH = 32 };
#define WEB_CLOSE_WAIT UINT64_C(5000000000)

struct WebRuntime {
    CURLM *multi;
    size_t count;
};

struct WebTransfer {
    WebRuntime *runtime;
    CURL *easy;
    struct curl_slist *headers;
    FileBytes response;
    FileBytes incoming_headers;
    FileBytes outgoing;
    size_t limit;
    size_t sent;
    size_t close_size;
    uint8_t close_data[2 + WEB_CLOSE_REASON_LIMIT];
    uint64_t close_deadline;
    unsigned send_flags;
    unsigned receive_flags;
    size_t control_count;
    uint8_t control[2 + WEB_CLOSE_REASON_LIMIT];
    const char *failure;
    char details[CURL_ERROR_SIZE];
    bool added;
    bool done;
    bool websocket;
    bool close_requested;
    bool close_sent;
    bool close_received;
    bool closed;
};

const char *web_runtime_create(WebRuntime **result)
{
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        return "cannot initialize libcurl";
    }
    WebRuntime *runtime = calloc(1, sizeof *runtime);
    if (runtime) {
        runtime->multi = curl_multi_init();
    }
    if (!runtime || !runtime->multi) {
        free(runtime);
        curl_global_cleanup();
        return "cannot initialize web transfers";
    }
    *result = runtime;
    return NULL;
}

void web_runtime_destroy(WebRuntime *runtime)
{
    if (runtime) {
        curl_multi_cleanup(runtime->multi);
        free(runtime);
        curl_global_cleanup();
    }
}

static void detach(WebTransfer *transfer)
{
    if (transfer->added) {
        curl_multi_remove_handle(transfer->runtime->multi, transfer->easy);
        transfer->added = false;
    }
}

void web_transfer_destroy(WebTransfer *transfer)
{
    if (transfer) {
        detach(transfer);
        curl_easy_cleanup(transfer->easy);
        curl_slist_free_all(transfer->headers);
        free(transfer->response.data);
        free(transfer->incoming_headers.data);
        free(transfer->outgoing.data);
        --transfer->runtime->count;
        free(transfer);
    }
}

static const char *append_bytes(FileBytes *buffer, const void *bytes, size_t count, size_t limit)
{
    if (count > limit - buffer->count) {
        return "web response exceeds its size limit";
    }
    if (count) {
        if (!reserve(&buffer->data, &buffer->capacity, buffer->count + count, 1)) {
            return "out of memory reading web data";
        }
        memcpy(buffer->data + buffer->count, bytes, count);
    }
    buffer->count += count;
    return NULL;
}

static size_t receive_body(char *bytes, size_t unit, size_t length, void *userdata)
{
    WebTransfer *transfer = userdata;
    if (unit && length > SIZE_MAX / unit) {
        return 0;
    }
    size_t count = unit * length;
    transfer->failure = append_bytes(&transfer->response, bytes, count, transfer->limit);
    return transfer->failure ? 0 : count;
}

static size_t receive_header(char *bytes, size_t unit, size_t length, void *userdata)
{
    WebTransfer *transfer = userdata;
    if (unit && length > SIZE_MAX / unit) {
        return 0;
    }
    size_t count = unit * length;
    if (count >= 5 && memcmp(bytes, "HTTP/", 5) == 0) {
        transfer->response.count = 0;
    }
    transfer->failure = append_bytes(&transfer->incoming_headers, bytes, count, WEB_HEADERS_SIZE);
    return transfer->failure ? 0 : count;
}

static bool header_name(Text name)
{
    if (!name.length || name.length > 128) {
        return false;
    }
    for (size_t i = 0; i < name.length; ++i) {
        char c = name.data[i];
        if (!c || !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    strchr("!#$%&'*+-.^_`|~", c))) {
            return false;
        }
    }
    return true;
}

static bool ascii_equal(Text name, const char *lower)
{
    if (strlen(lower) != name.length) {
        return false;
    }
    for (size_t i = 0; i < name.length; ++i) {
        char c = name.data[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c + ('a' - 'A'));
        }
        if (c != lower[i]) {
            return false;
        }
    }
    return true;
}

static const char *set_headers(WebTransfer *transfer, const WebOptions *options)
{
    size_t total = 0;
    for (size_t i = 0; i < options->header_count; ++i) {
        WebHeader header = options->headers[i];
        if (!header_name(header.name) || header.value.length > 8192 ||
            ascii_equal(header.name, "content-length") || ascii_equal(header.name, "transfer-encoding")) {
            return "invalid or transport-managed web header";
        }
        for (size_t j = 0; j < header.value.length; ++j) {
            unsigned char c = (unsigned char)header.value.data[j];
            if ((c < 0x20 && c != '\t') || c == 0x7f) {
                return "web header values cannot contain control characters";
            }
        }
        total += header.name.length + header.value.length + 2;
        if (total > 16384) {
            return "request headers exceed 16 KiB";
        }
        char line[8324];
        memcpy(line, header.name.data, header.name.length);
        if (header.value.length) {
            line[header.name.length] = ':';
            line[header.name.length + 1] = ' ';
            memcpy(line + header.name.length + 2, header.value.data, header.value.length);
            line[header.name.length + 2 + header.value.length] = '\0';
        } else {
            line[header.name.length] = ';';
            line[header.name.length + 1] = '\0';
        }
        struct curl_slist *extended = curl_slist_append(transfer->headers, line);
        if (!extended) {
            return "out of memory setting web request headers";
        }
        transfer->headers = extended;
    }
    return NULL;
}

static const char *http_method(HttpMethod method)
{
    static const char *const methods[HTTP_METHOD_COUNT] = {
        [HTTP_GET] = "GET", [HTTP_HEAD] = "HEAD", [HTTP_POST] = "POST", [HTTP_PUT] = "PUT",
        [HTTP_PATCH] = "PATCH", [HTTP_DELETE] = "DELETE", [HTTP_OPTIONS] = "OPTIONS",
    };
    return (unsigned)method < HTTP_METHOD_COUNT ? methods[method] : NULL;
}

static bool protocol_available(const char *scheme)
{
    const curl_version_info_data *version = curl_version_info(CURLVERSION_NOW);
    for (const char *const *protocol = version->protocols; protocol && *protocol; ++protocol) {
        if (strcmp(*protocol, scheme) == 0) {
            return true;
        }
    }
    return false;
}

#define WEB_SET(option, value) do { \
    if (code == CURLE_OK) { \
        code = curl_easy_setopt(transfer->easy, option, value); \
    } \
} while (0)

static const char *configure_web(WebTransfer *transfer, const WebOptions *options)
{
    if (!options->url.length || options->url.length > 8192 || memchr(options->url.data, '\0', options->url.length)) {
        return "web URL must contain 1..8192 bytes";
    }
    char url[8193];
    memcpy(url, options->url.data, options->url.length);
    url[options->url.length] = '\0';
    CURLU *parsed = curl_url();
    if (!parsed) {
        return "out of memory parsing web URL";
    }
    char *scheme = NULL;
    CURLUcode parsed_code = curl_url_set(parsed, CURLUPART_URL, url, 0);
    if (parsed_code == CURLUE_OK) {
        parsed_code = curl_url_get(parsed, CURLUPART_SCHEME, &scheme, 0);
    }
    curl_url_cleanup(parsed);
    if (parsed_code != CURLUE_OK) {
        curl_free(scheme);
        return "invalid web URL";
    }
    bool secure = strcmp(scheme, transfer->websocket ? "wss" : "https") == 0;
    bool clear = strcmp(scheme, transfer->websocket ? "ws" : "http") == 0;
    bool supported = (secure || clear) && protocol_available(scheme);
    curl_free(scheme);
    if (!supported) {
        return transfer->websocket ? "URL needs a supported ws or wss scheme" : "URL needs a supported http or https scheme";
    }
    const char *failure = set_headers(transfer, options);
    if (failure) {
        return failure;
    }
    transfer->limit = options->limit;
    CURLcode code = CURLE_OK;
    WEB_SET(CURLOPT_URL, url);
    WEB_SET(CURLOPT_PROTOCOLS_STR, transfer->websocket ? "ws,wss" : "http,https");
    WEB_SET(CURLOPT_REDIR_PROTOCOLS_STR, secure ? "https" : "http,https");
    WEB_SET(CURLOPT_NOSIGNAL, 1L);
    WEB_SET(CURLOPT_TIMEOUT_MS, options->timeout_ms);
    WEB_SET(CURLOPT_CONNECTTIMEOUT_MS, options->timeout_ms);
    WEB_SET(CURLOPT_SSL_VERIFYPEER, 1L);
    WEB_SET(CURLOPT_SSL_VERIFYHOST, 2L);
    WEB_SET(CURLOPT_HTTPHEADER, transfer->headers);
    WEB_SET(CURLOPT_HEADERFUNCTION, receive_header);
    WEB_SET(CURLOPT_HEADERDATA, transfer);
    WEB_SET(CURLOPT_ERRORBUFFER, transfer->details);
    WEB_SET(CURLOPT_PRIVATE, transfer);
    if (options->certificate.length) {
        struct curl_blob blob = {(void *)options->certificate.data, options->certificate.length, CURL_BLOB_COPY};
        WEB_SET(CURLOPT_CAINFO_BLOB, &blob);
    }
    if (transfer->websocket) {
        WEB_SET(CURLOPT_CONNECT_ONLY, 2L);
        WEB_SET(CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    } else {
        const char *method = http_method(options->method);
        if (!method) {
            return "HTTP method must be GET, HEAD, POST, PUT, PATCH, DELETE or OPTIONS";
        }
        if (options->method == HTTP_HEAD && options->body.length) {
            return "HTTP HEAD requests do not accept a body";
        }
        WEB_SET(CURLOPT_FOLLOWLOCATION, options->redirects ? (long)CURLFOLLOW_OBEYCODE : 0L);
        WEB_SET(CURLOPT_MAXREDIRS, options->redirects);
        WEB_SET(CURLOPT_ACCEPT_ENCODING, "");
        WEB_SET(CURLOPT_MAXFILESIZE_LARGE, (curl_off_t)options->limit);
        WEB_SET(CURLOPT_WRITEFUNCTION, receive_body);
        WEB_SET(CURLOPT_WRITEDATA, transfer);
        if (options->method == HTTP_HEAD) {
            WEB_SET(CURLOPT_NOBODY, 1L);
        } else {
            if (options->body.length || options->method == HTTP_POST) {
                const char *data = options->body.length ? options->body.data : "";
                WEB_SET(CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)options->body.length);
                WEB_SET(CURLOPT_COPYPOSTFIELDS, data);
            }
            WEB_SET(CURLOPT_CUSTOMREQUEST, method);
        }
    }
    return code == CURLE_OK ? NULL : curl_easy_strerror(code);
}

#undef WEB_SET

static const char *start_web(WebRuntime *runtime, const WebOptions *options, bool websocket, WebTransfer **result)
{
    if (runtime->count >= WEB_WORK_LIMIT) {
        return "web handle limit exceeded";
    }
    WebTransfer *transfer = calloc(1, sizeof *transfer);
    if (!transfer) {
        return "out of memory starting web transfer";
    }
    transfer->runtime = runtime;
    transfer->websocket = websocket;
    ++runtime->count;
    transfer->easy = curl_easy_init();
    const char *failure = transfer->easy ? configure_web(transfer, options) : "cannot allocate curl easy handle";
    if (!failure) {
        CURLMcode code = curl_multi_add_handle(runtime->multi, transfer->easy);
        transfer->added = code == CURLM_OK;
        if (!transfer->added) {
            failure = curl_multi_strerror(code);
        }
    }
    if (failure) {
        web_transfer_destroy(transfer);
    } else {
        *result = transfer;
    }
    return failure;
}

const char *web_http_start(WebRuntime *runtime, const WebOptions *options, WebTransfer **result)
{
    return start_web(runtime, options, false, result);
}

const char *web_socket_open(WebRuntime *runtime, const WebOptions *options, WebTransfer **result)
{
    return start_web(runtime, options, true, result);
}

static const char *pump_web(WebRuntime *runtime)
{
    int running;
    CURLMcode code = curl_multi_perform(runtime->multi, &running);
    if (code != CURLM_OK) {
        return curl_multi_strerror(code);
    }
    int remaining;
    CURLMsg *message;
    while ((message = curl_multi_info_read(runtime->multi, &remaining))) {
        if (message->msg != CURLMSG_DONE) {
            continue;
        }
        char *user;
        if (curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, &user) != CURLE_OK || !user) {
            return "curl transfer lost its state";
        }
        WebTransfer *transfer = (WebTransfer *)user;
        transfer->done = true;
        if (message->data.result != CURLE_OK && !transfer->failure) {
            transfer->failure = transfer->details[0] ? transfer->details : curl_easy_strerror(message->data.result);
        }
        if (!transfer->websocket || transfer->failure) {
            detach(transfer);
        }
    }
    return NULL;
}

const char *web_http_poll(WebTransfer *transfer, WebResponse *response)
{
    *response = (WebResponse){0};
    const char *failure = transfer->done ? transfer->failure : pump_web(transfer->runtime);
    if (failure || transfer->failure || !transfer->done) {
        return failure ? failure : transfer->failure;
    }
    char *url;
    CURLcode code = curl_easy_getinfo(transfer->easy, CURLINFO_EFFECTIVE_URL, &url);
    if (code == CURLE_OK) {
        code = curl_easy_getinfo(transfer->easy, CURLINFO_RESPONSE_CODE, &response->status);
    }
    if (code != CURLE_OK) {
        return curl_easy_strerror(code);
    }
    response->available = true;
    response->url = text_from_cstr(url);
    response->body = (Text){(const char *)transfer->response.data, transfer->response.count};
    response->headers = (Text){(const char *)transfer->incoming_headers.data, transfer->incoming_headers.count};
    return NULL;
}

void web_http_cancel(WebTransfer *transfer)
{
    if (!transfer->done) {
        detach(transfer);
        transfer->done = true;
        transfer->failure = "HTTP request cancelled";
    }
}

static const char *fail_socket(WebTransfer *transfer, const char *failure)
{
    transfer->failure = failure;
    transfer->closed = true;
    detach(transfer);
    return failure;
}

static const char *flush_socket(WebTransfer *transfer)
{
    if (!transfer->send_flags && transfer->close_requested && !transfer->close_sent) {
        transfer->send_flags = CURLWS_CLOSE;
        transfer->sent = 0;
    }
    if (transfer->send_flags) {
        bool closing = transfer->send_flags == CURLWS_CLOSE;
        size_t count = closing ? transfer->close_size : transfer->outgoing.count;
        const uint8_t *bytes = closing ? transfer->close_data : transfer->outgoing.data;
        size_t sent = 0;
        const void *data = count ? bytes + transfer->sent : (const void *)"";
        CURLcode code = curl_ws_send(transfer->easy, data, count - transfer->sent, &sent, 0, transfer->send_flags);
        if (code != CURLE_OK && code != CURLE_AGAIN) {
            return fail_socket(transfer, curl_easy_strerror(code));
        }
        transfer->sent += sent;
        if (code == CURLE_OK && transfer->sent == count) {
            transfer->send_flags = 0;
            transfer->outgoing.count = 0;
            if (closing) {
                transfer->close_sent = true;
            }
        }
    }
    if (transfer->close_requested) {
        uint64_t now;
        if (!runtime_clock_now(&now)) {
            return fail_socket(transfer, "cannot read WebSocket close deadline");
        }
        if (transfer->close_sent && transfer->close_received) {
            detach(transfer);
            transfer->closed = true;
        } else if (now >= transfer->close_deadline) {
            return fail_socket(transfer, "WebSocket close handshake timed out");
        }
    }
    return NULL;
}

const char *web_socket_status(WebTransfer *transfer, WebSocketState *status)
{
    const char *failure = transfer->done ? transfer->failure : pump_web(transfer->runtime);
    if (failure || transfer->failure) {
        return failure ? failure : transfer->failure;
    }
    if (transfer->done && !transfer->closed) {
        failure = flush_socket(transfer);
        if (failure) {
            return failure;
        }
    }
    if (status) {
        *status = transfer->closed ? WS_CLOSED : !transfer->done ? WS_CONNECTING :
                  transfer->close_requested ? WS_CLOSING : WS_OPEN;
    }
    return NULL;
}

const char *web_socket_send(WebTransfer *transfer, Text data, bool binary, bool *queued)
{
    *queued = false;
    const char *failure = web_socket_status(transfer, NULL);
    if (failure) {
        return failure;
    }
    if (!transfer->done || transfer->send_flags) {
        return NULL;
    }
    if (transfer->closed || transfer->close_requested) {
        return "WebSocket is closing or closed";
    }
    failure = append_bytes(&transfer->outgoing, data.data, data.length, WEB_OUTBOUND_LIMIT);
    if (!failure) {
        transfer->send_flags = binary ? CURLWS_BINARY : CURLWS_TEXT;
        transfer->sent = 0;
        *queued = true;
        failure = flush_socket(transfer);
    }
    return failure;
}

static bool close_code(unsigned code)
{
    return (code >= 1000 && code <= 1014 && code != 1004 && code != 1005 && code != 1006) ||
           (code >= 3000 && code <= 4999);
}

static bool utf8_text(Text text)
{
    size_t offset = 0;
    while (offset < text.length) {
        size_t width = utf8_width(text.data + offset, text.length - offset);
        if (!width) {
            return false;
        }
        offset += width;
    }
    return true;
}

static const char *begin_close(WebTransfer *transfer, const uint8_t *data, size_t size)
{
    if (!transfer->close_requested) {
        uint64_t now;
        if (!runtime_clock_now(&now) || now > UINT64_MAX - WEB_CLOSE_WAIT) {
            return fail_socket(transfer, "cannot start WebSocket close handshake");
        }
        if (size) {
            memcpy(transfer->close_data, data, size);
        }
        transfer->close_size = size;
        transfer->close_requested = true;
        transfer->close_deadline = now + WEB_CLOSE_WAIT;
    }
    return flush_socket(transfer);
}

const char *web_socket_close(WebTransfer *transfer, unsigned code, Text reason)
{
    if (!close_code(code) || reason.length > WEB_CLOSE_REASON_LIMIT || !utf8_text(reason)) {
        return "invalid WebSocket close code or UTF-8 reason";
    }
    if (!transfer->done) {
        detach(transfer);
        transfer->done = transfer->closed = true;
    }
    if (transfer->closed) {
        return transfer->failure;
    }
    uint8_t data[2 + WEB_CLOSE_REASON_LIMIT] = {(uint8_t)(code >> 8), (uint8_t)code};
    if (reason.length) {
        memcpy(data + 2, reason.data, reason.length);
    }
    return begin_close(transfer, data, 2 + reason.length);
}

static const char *receive_control(WebTransfer *transfer, const struct curl_ws_frame *frame, const uint8_t *bytes,
                                   size_t count, WebMessage *message)
{
    if (frame->offset == 0) {
        transfer->control_count = 0;
    }
    if (count > sizeof transfer->control - transfer->control_count ||
        frame->bytesleft > (curl_off_t)(sizeof transfer->control - transfer->control_count - count)) {
        return fail_socket(transfer, "WebSocket close frame exceeds 125 bytes");
    }
    memcpy(transfer->control + transfer->control_count, bytes, count);
    transfer->control_count += count;
    if (frame->bytesleft) {
        return NULL;
    }
    size_t size = transfer->control_count;
    if (size == 1) {
        return fail_socket(transfer, "WebSocket sent a truncated close code");
    }
    unsigned code = size >= 2 ? ((unsigned)transfer->control[0] << 8) | transfer->control[1] : 0;
    Text reason = {(const char *)transfer->control + 2, size >= 2 ? size - 2 : 0};
    if ((size && !close_code(code)) || !utf8_text(reason)) {
        return fail_socket(transfer, "WebSocket sent an invalid close code or UTF-8 reason");
    }
    transfer->close_received = true;
    *message = (WebMessage){.kind = WEB_CLOSE, .code = code, .data = reason, .available = true};
    return begin_close(transfer, transfer->control, size);
}

const char *web_socket_receive(WebTransfer *transfer, WebMessage *message)
{
    *message = (WebMessage){0};
    const char *failure = web_socket_status(transfer, NULL);
    if (failure || !transfer->done || transfer->closed || transfer->close_received) {
        return failure;
    }
    for (size_t i = 0; i < WEB_SOCKET_READ_BATCH; ++i) {
        uint8_t bytes[8192];
        size_t count = 0;
        const struct curl_ws_frame *frame;
        CURLcode code = curl_ws_recv(transfer->easy, bytes, sizeof bytes, &count, &frame);
        if (code == CURLE_AGAIN) {
            return NULL;
        }
        if (code != CURLE_OK) {
            return fail_socket(transfer, curl_easy_strerror(code));
        }
        unsigned flags = (unsigned)frame->flags;
        if (flags & CURLWS_CLOSE) {
            failure = receive_control(transfer, frame, bytes, count, message);
            if (failure || message->available) {
                return failure;
            }
            continue;
        }
        if (flags & (CURLWS_PING | CURLWS_PONG)) {
            continue;
        }
        unsigned type = flags & (CURLWS_TEXT | CURLWS_BINARY);
        if (!type || (transfer->receive_flags && transfer->receive_flags != type)) {
            return fail_socket(transfer, "invalid WebSocket message type");
        }
        transfer->receive_flags = type;
        if (count > transfer->limit - transfer->response.count ||
            frame->bytesleft > (curl_off_t)(transfer->limit - transfer->response.count - count)) {
            return fail_socket(transfer, "WebSocket message exceeds its size limit");
        }
        failure = append_bytes(&transfer->response, bytes, count, transfer->limit);
        if (failure) {
            return fail_socket(transfer, failure);
        }
        if (!frame->bytesleft && !(flags & CURLWS_CONT)) {
            Text data = {(const char *)transfer->response.data, transfer->response.count};
            if (type == CURLWS_TEXT && !utf8_text(data)) {
                return fail_socket(transfer, "WebSocket text is not valid UTF-8");
            }
            *message = (WebMessage){.kind = type == CURLWS_TEXT ? WEB_TEXT : WEB_BINARY,
                                    .data = data, .available = true};
            transfer->response.count = 0;
            transfer->receive_flags = 0;
            return NULL;
        }
    }
    return NULL;
}
