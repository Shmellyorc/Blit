addToLibrary({
    $BlitWeb: {
        transfers: new Map(),
        encode: text => new TextEncoder().encode(text),
        decode: (ptr, size) => new TextDecoder("utf-8", {fatal: true, ignoreBOM: true})
            .decode(HEAPU8.subarray(ptr, ptr + size)),
        fail(item, message) {
            item.fields[3] = BlitWeb.encode(message);
        },
        url(ptr, size, protocols) {
            const url = new URL(BlitWeb.decode(ptr, size));
            if (!protocols.includes(url.protocol) || url.username || url.password) {
                throw new Error("Invalid transport URL");
            }
            return url.toString();
        },
        field(item, index) {
            return index === 0 && item.socket ? item.queue[0]?.data : item.fields[index];
        },
    },

    blit_web_create__sig: "vp",
    blit_web_create__deps: ["$BlitWeb"],
    blit_web_create(key) {
        BlitWeb.transfers.set(key, {
            fields: [], status: 0, headers: new Headers(), queue: [], queuedBytes: 0,
        });
    },

    blit_web_destroy__sig: "vp",
    blit_web_destroy__deps: ["$BlitWeb"],
    blit_web_destroy(key) {
        const item = BlitWeb.transfers.get(key);
        BlitWeb.transfers.delete(key);
        clearTimeout(item.timer);
        item.abort?.abort();
        if (item.socket) {
            item.socket.onmessage = item.socket.onclose = item.socket.onerror = item.socket.onopen = null;
            item.socket.close();
        }
    },

    blit_web_header__sig: "ippppp",
    blit_web_header__deps: ["$BlitWeb"],
    blit_web_header(key, namePtr, nameSize, valuePtr, valueSize) {
        try {
            const name = BlitWeb.decode(namePtr, nameSize).toLowerCase();
            const value = BlitWeb.decode(valuePtr, valueSize);
            const restricted = /^(?:accept-charset|accept-encoding|access-control-request-headers|access-control-request-method|connection|content-length|cookie2?|date|dnt|expect|host|keep-alive|origin|referer|set-cookie|te|trailer|transfer-encoding|upgrade|user-agent|via|proxy-.*|sec-.*)$/;
            const override = ["x-http-method", "x-http-method-override", "x-method-override"].includes(name);
            if (restricted.test(name) || (override && /(?:^|,)\s*(connect|trace|track)\s*(?:,|$)/i.test(value))) {
                return false;
            }
            BlitWeb.transfers.get(key).headers.append(name, value);
            return true;
        } catch {
            return false;
        }
    },

    blit_web_http__sig: "ipppipppp",
    blit_web_http__deps: ["$BlitWeb"],
    blit_web_http(key, urlPtr, urlSize, method, bodyPtr, bodySize, limit, timeout) {
        const item = BlitWeb.transfers.get(key);
        let url;
        try {
            url = BlitWeb.url(urlPtr, urlSize, ["http:", "https:"]);
        } catch {
            return false;
        }
        const methods = ["GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS"];
        item.abort = new AbortController();
        const options = {
            method: methods[method], headers: item.headers, signal: item.abort.signal,
            redirect: "manual",
        };
        if (bodySize) {
            options.body = HEAPU8.slice(bodyPtr, bodyPtr + bodySize);
        }
        item.timer = setTimeout(() => {
            BlitWeb.fail(item, "HTTP request timed out");
            item.abort.abort();
        }, timeout);
        (async () => {
            try {
                const response = await fetch(url, options);
                if (response.type === "opaqueredirect") {
                    BlitWeb.fail(item, "the browser does not expose unfollowed HTTP redirects");
                    return;
                }
                const headers = BlitWeb.encode(Array.from(response.headers, ([name, value]) =>
                    `${name}: ${value}\r\n`).join(""));
                if (headers.byteLength > 65536) {
                    BlitWeb.fail(item, "web response headers exceed their size limit");
                    item.abort.abort();
                    return;
                }
                const chunks = [];
                let length = 0;
                if (response.body) {
                    const reader = response.body.getReader();
                    for (;;) {
                        const {value, done} = await reader.read();
                        if (done) {
                            break;
                        }
                        length += value.byteLength;
                        if (length > limit) {
                            BlitWeb.fail(item, "web response exceeds its size limit");
                            item.abort.abort();
                            return;
                        }
                        chunks.push(value);
                    }
                }
                const body = new Uint8Array(length);
                let offset = 0;
                for (const chunk of chunks) {
                    body.set(chunk, offset);
                    offset += chunk.byteLength;
                }
                item.fields[0] = body;
                item.fields[1] = headers;
                item.fields[2] = BlitWeb.encode(response.url);
                item.status = response.status;
            } catch {
                if (!item.abort.signal.aborted) {
                    BlitWeb.fail(item, "browser HTTP request failed (network error or access restricted by the browser)");
                }
            } finally {
                clearTimeout(item.timer);
            }
        })();
        return true;
    },

    blit_web_http_status__sig: "ip",
    blit_web_http_status__deps: ["$BlitWeb"],
    blit_web_http_status(key) {
        return BlitWeb.transfers.get(key).status;
    },

    blit_web_cancel__sig: "vp",
    blit_web_cancel__deps: ["$BlitWeb"],
    blit_web_cancel(key) {
        const item = BlitWeb.transfers.get(key);
        if (!item.status && !item.abort.signal.aborted) {
            BlitWeb.fail(item, "HTTP request cancelled");
            item.abort.abort();
        }
    },

    blit_web_socket__sig: "ippppp",
    blit_web_socket__deps: ["$BlitWeb"],
    blit_web_socket(key, urlPtr, urlSize, limit, timeout) {
        const item = BlitWeb.transfers.get(key);
        let socket;
        try {
            socket = new WebSocket(BlitWeb.url(urlPtr, urlSize, ["ws:", "wss:"]));
        } catch {
            return false;
        }
        item.socket = socket;
        socket.binaryType = "arraybuffer";
        item.timer = setTimeout(() => {
            BlitWeb.fail(item, "WebSocket connection timed out");
            socket.close();
        }, timeout);
        socket.onopen = () => clearTimeout(item.timer);
        socket.onerror = () => {
            if (!item.fields[3]) {
                BlitWeb.fail(item, "browser WebSocket connection failed");
            }
        };
        socket.onmessage = event => {
            const text = typeof event.data === "string";
            const data = text ? BlitWeb.encode(event.data) : new Uint8Array(event.data);
            if (item.queue.length >= 128 || data.byteLength > limit - item.queuedBytes) {
                BlitWeb.fail(item, "browser WebSocket receive queue exceeds its size limit");
                socket.close(4001);
                return;
            }
            item.queuedBytes += data.byteLength;
            item.queue.push({kind: text ? 1 : 2, code: 0, data});
        };
        socket.onclose = event => {
            clearTimeout(item.timer);
            const data = BlitWeb.encode(event.reason);
            item.queuedBytes += data.byteLength;
            item.queue.push({kind: 3, code: event.code, data});
        };
        return true;
    },

    blit_web_socket_state__sig: "ip",
    blit_web_socket_state__deps: ["$BlitWeb"],
    blit_web_socket_state(key) {
        return BlitWeb.transfers.get(key).socket.readyState;
    },

    blit_web_socket_write__sig: "ipppi",
    blit_web_socket_write__deps: ["$BlitWeb"],
    blit_web_socket_write(key, ptr, size, binary) {
        const socket = BlitWeb.transfers.get(key).socket;
        if (socket.readyState >= WebSocket.CLOSING) {
            return -1;
        }
        if (socket.readyState !== WebSocket.OPEN || socket.bufferedAmount + size > 1024 * 1024) {
            return 0;
        }
        try {
            socket.send(binary ? HEAPU8.slice(ptr, ptr + size) : BlitWeb.decode(ptr, size));
            return 1;
        } catch {
            return -1;
        }
    },

    blit_web_message_kind__sig: "ip",
    blit_web_message_kind__deps: ["$BlitWeb"],
    blit_web_message_kind(key) {
        return BlitWeb.transfers.get(key).queue[0]?.kind || 0;
    },

    blit_web_message_code__sig: "ip",
    blit_web_message_code__deps: ["$BlitWeb"],
    blit_web_message_code(key) {
        return BlitWeb.transfers.get(key).queue[0].code;
    },

    blit_web_message_pop__sig: "vp",
    blit_web_message_pop__deps: ["$BlitWeb"],
    blit_web_message_pop(key) {
        const item = BlitWeb.transfers.get(key);
        item.queuedBytes -= item.queue.shift().data.byteLength;
    },

    blit_web_socket_end__sig: "ipipp",
    blit_web_socket_end__deps: ["$BlitWeb"],
    blit_web_socket_end(key, code, ptr, size) {
        try {
            const item = BlitWeb.transfers.get(key);
            item.socket.close(code, BlitWeb.decode(ptr, size));
            clearTimeout(item.timer);
            return true;
        } catch {
            return false;
        }
    },

    blit_web_size__sig: "ppi",
    blit_web_size__deps: ["$BlitWeb"],
    blit_web_size(key, index) {
        return BlitWeb.field(BlitWeb.transfers.get(key), index)?.byteLength || 0;
    },

    blit_web_copy__sig: "vpipp",
    blit_web_copy__deps: ["$BlitWeb"],
    blit_web_copy(key, index, ptr, size) {
        const data = BlitWeb.field(BlitWeb.transfers.get(key), index);
        HEAPU8.set(data.subarray(0, size), ptr);
    },
});
