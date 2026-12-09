#ifndef PROXY_H
#define PROXY_H

#include "cache.h"
#include "parser.h"
#include <stdint.h>

#define DEFAULT_RESP_BUF_CAPACITY 8192
#define DEFAULT_REQ_BUF_CAPACITY 8192
#define TIMEOUT_MS 5000
#define MAX_CONN_REQ 128

typedef struct 
{
    cache_map_t* cache_map;
    cache_entry_t* cache_entry;
    char* method;
    char* url;
    char* buffer;
    int conn;
    int bytes_read;
    int64_t thread_start_ms;
    int port;
} args_t;

typedef struct 
{
    char* host;
    char* path;
    int sockfd;
    char* resp_buffer;
    cache_entry_t* cache_entry;
    int cache_added;
} response_send_context_t;

const char* get_reason_phrase(int status);
void send_cached_response(int conn, cache_entry_t* cache_entry);
void* send_response(void* arg);
int send_whole(int fd, const void* buffer, size_t length);
int execute_response(args_t* args, response_send_context_t* ctx);

#endif