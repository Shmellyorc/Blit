#ifndef BLIT_RPC_H
#define BLIT_RPC_H

#include "file_system.h"
#include "value.h"

enum { RPC_ARGUMENT_LIMIT = 16, RPC_NAME_LIMIT = 64, RPC_ERROR_LIMIT = 256 };
#define RPC_MESSAGE_LIMIT ((size_t)64 * 1024)

typedef enum { RPC_REQUEST = 1, RPC_NOTICE, RPC_REPLY, RPC_ERROR } RpcKind;

typedef struct {
    Value value;
    // Byte arrays use a length-delimited view in the wire codec.
    bool bytes;
} RpcField;

typedef struct {
    RpcKind kind;
    uint32_t id;
    Text name;
    size_t count;
    RpcField fields[RPC_ARGUMENT_LIMIT];
} RpcMessage;

typedef struct RpcBinding RpcBinding;
typedef struct {
    RpcBinding *data;
    size_t count;
    size_t capacity;
} RpcRegistry;

bool rpc_name_valid(Text name);
const char *rpc_encode(const RpcMessage *message, FileBytes *bytes);
// Names, strings and byte fields borrow storage from data.
const char *rpc_decode(const uint8_t *data, size_t size, RpcMessage *message);
const char *rpc_register(RpcRegistry *registry, Text name, Value handler);
bool rpc_lookup(const RpcRegistry *registry, Text name, Value *handler);
void rpc_registry_destroy(RpcRegistry *registry);

#endif
