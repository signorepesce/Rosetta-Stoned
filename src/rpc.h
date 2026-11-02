#pragma once
#include "common.h"
#include "json.h"
typedef struct Rpc Rpc;
typedef struct {
    JArena arena;
    JVal *msg;
} RpcMsg;
Rpc *rpc_spawn(char *const argv[], const char *cwd, char *err, size_t errlen);
int rpc_send(Rpc *r, const char *json, size_t n);
int rpc_poll(Rpc *r, RpcMsg *out);
void rpc_msg_free(RpcMsg *m);
int rpc_alive(Rpc *r);
int rpc_pid(Rpc *r);
void rpc_close(Rpc *r);
int tool_resolve(const char *name, char *out, size_t cap);
int devtools_ok(void);
