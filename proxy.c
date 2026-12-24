#include <stdio.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include "parser.h"
#include <netdb.h>
#include <pthread.h>
#include <stdatomic.h>
#include "proxy.h"
#include <signal.h>

#define PORT 80
#define TIMEOUT_MS 5000

atomic_bool running = 1;
void handle_sigint(int sig) 
{
    atomic_store(&running, 0);
    (void)sig;
}

const char* get_reason_phrase(int status) 
{
    switch (status) 
    {
        case 200: return "OK";
        case 404: return "Not Found";
        default:  return "Unknown";
        //че нибудь ещё
    }
}

int send_whole(int fd, const void* buffer, size_t length)
{
    const char* p = buffer;
    while (length > 0) 
    {
        ssize_t n = send(fd, p, length, 0);
        if (n <= 0) return -1;
        p += n;
        length -= n;
    }
    return 0;
}

void send_cached_response(int conn, cache_entry_t* cache_entry)
{
    char line_buf[4096];
    int len;

    len = snprintf(line_buf, sizeof(line_buf), "HTTP/1.0 %d %s\r\n", cache_entry->status, get_reason_phrase(cache_entry->status));
    send_whole(conn, line_buf, len);
    
    for (size_t i = 0; i < cache_entry->headers.count; i++) 
    {
        len = snprintf(line_buf, sizeof(line_buf), "%s: %s\r\n", cache_entry->headers.items[i].name, cache_entry->headers.items[i].value);
        send_whole(conn, line_buf, len);
    }
    send_whole(conn, "\r\n", 2);
    if (cache_entry->size > 0 && cache_entry->body) send_whole(conn, cache_entry->body, cache_entry->size);
}

int execute_response(args_t* args, response_send_context_t* ctx)
{
    cache_map_t* cache_map = args->cache_map;
    char* method = args->method;
    char* url = args->url;
    char* buffer = args->buffer;
    int conn = args->conn;
    int bytes_read = args->bytes_read;
    int port = args->port;

    if (parse_url(url, &ctx->host, &port, &ctx->path) == -1)
    {
        perror("parse_url fail");
        return -1;
    }

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    struct addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res;
    if (getaddrinfo(ctx->host, port_str, &hints, &res) != 0)
    {
        perror("getaddrinfo fail"); 
        return -1;
    }

    for (struct addrinfo *p = res; p != NULL; p = p->ai_next) 
    {
        ctx->sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (ctx->sockfd < 0) continue;
        if (connect(ctx->sockfd, p->ai_addr, p->ai_addrlen) == 0) break;
        close(ctx->sockfd);
        ctx->sockfd = -1;
    }
    freeaddrinfo(res);

    if (ctx->sockfd < 0) 
    {
        perror("sock_fd fail"); 
        return -1;
    }

    char forward_buf[8192];
    char* first_line_end = strstr(buffer, "\r\n");
    if (!first_line_end)
    {
        perror("parsing fail");
        return -1;
    }

    int header_len = snprintf(forward_buf, sizeof(forward_buf), "%s %s HTTP/1.0\r\nHost: %s\r\n", method, ctx->path, ctx->host);
    size_t remaining = bytes_read - (first_line_end + 2 - buffer);
    memcpy(forward_buf + header_len, first_line_end + 2, remaining);
    //send(sockfd, forward_buf, header_len + remaining, 0);
    if (send_whole(ctx->sockfd, forward_buf, header_len + remaining) == -1)
    {
        perror("send forward fail");
        return -1;
    }

    size_t resp_capacity = DEFAULT_RESP_BUF_CAPACITY;
    ctx->resp_buffer = malloc(resp_capacity);
    if (!ctx->resp_buffer) 
    {
        perror("malloc resp_buffer fail");
        return -1;
    }
    ssize_t resp_bytes = 0;
    ssize_t n;
    while ((n = recv(ctx->sockfd, ctx->resp_buffer + resp_bytes, resp_capacity - resp_bytes - 1, 0)) > 0)
    {
        resp_bytes += n;
        if (resp_bytes >= resp_capacity - 1)
        {
            resp_capacity *= 2;
            char* temp = realloc(ctx->resp_buffer, resp_capacity);
            if (!temp)
            {
                perror("realloc resp_buffer fail");
                return -1;
            }
            ctx->resp_buffer = temp;
        }
    }
    ctx->resp_buffer[resp_bytes] = '\0';

    ctx->cache_entry = malloc(sizeof(cache_entry_t));
    ctx->cache_entry->key.method = method;
    ctx->cache_entry->key.url = url;

    cache_entry_t* existing_entry = find_in_cache_map(cache_map, ctx->cache_entry->key);
    if (existing_entry != NULL)
    {
        free_cache_entry(existing_entry); 
        args->method = NULL; 
        args->url = NULL;

        goto send_block;
    }

    args->method = NULL;
    args->url = NULL;

    if (parse_response(ctx->resp_buffer, resp_bytes, &ctx->cache_entry->status, &ctx->cache_entry->headers, &ctx->cache_entry->body, &ctx->cache_entry->size) == 0) 
    {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        ctx->cache_entry->last_used_ms = (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
        if (add_to_cache_map(cache_map, ctx->cache_entry) == -1)
        {
            perror("add to cache map fail");
            return -1;
        }
    } 
    else 
    {
        perror("parse response fail");
        return -1;
    } 
    ctx->cache_added = 1;

    send_block: 

    if (send_whole(conn, ctx->resp_buffer, resp_bytes) == -1)
    {
        perror("send to client fail");
        return -1;
    } 
    return 0;
}

void* send_response(void* arg)
{
    pthread_detach(pthread_self());
    args_t* args = (args_t*)arg;
    int64_t start_ms = args->thread_start_ms;

    printf("cache miss: %s %s\n", args->method, args->url);

    response_send_context_t ctx = {0};
    ctx.sockfd = -1;
    execute_response(args, &ctx);

    if (ctx.sockfd >= 0) close(ctx.sockfd);
    close(args->conn);
    if (ctx.resp_buffer) free(ctx.resp_buffer);
    if (ctx.host) free(ctx.host);
    if (ctx.path) free(ctx.path);
    if (args->method) free(args->method);
    if (args->url) free(args->url);
    if (args->buffer) free(args->buffer);
    if (ctx.cache_entry && !ctx.cache_added) free_cache_entry(ctx.cache_entry);
    free(args);

    struct timespec end;
    clock_gettime(CLOCK_MONOTONIC, &end);
    int64_t end_ms = (int64_t)end.tv_sec * 1000 + end.tv_nsec / 1000000;
    printf("send time: %ld\n", end_ms - start_ms);
    return NULL;
}

int main(int argc, char* argv[])
{
    // puts(argv[0]);
    // puts(argv[1]);
    // puts(argv[2]);
    int port = atoi(argv[2]);
    printf("port: %d\n", port);

    struct sigaction sa;
    sa.sa_handler = handle_sigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);

    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) return 1;

    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);

    memset(&addr, 0, addr_len);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(listen_fd, (struct sockaddr *)&addr, addr_len) < 0) 
    {
        close(listen_fd);
        perror("bind fail"); 
        return 1;
    }

    if (listen(listen_fd, MAX_CONN_REQ) == -1) 
    { 
        close(listen_fd);
        perror("listen fail");  
        return 1; 
    }

    struct timeval timeout_val = { .tv_sec = TIMEOUT_MS/1000, .tv_usec = (TIMEOUT_MS % 1000) * 1000 };
    cache_map_t cache_map;
    init_cache_map(&cache_map);

    check_lifetimes_args_t cl_args = {.cache_map = &cache_map, .running = &running};

    pthread_t lifetime_thread_id;
    int rc = pthread_create(&lifetime_thread_id, NULL, check_lifetimes, &cl_args);
    if (rc != 0)
    {
        perror("check_lifetimes pthread_create fail");
        free_cache_map(&cache_map);
    }
    
    while (atomic_load(&running))
    {
        struct sockaddr_in client;
        socklen_t client_len = sizeof(client);
        
        int conn = accept(listen_fd, (struct sockaddr *)&client, &client_len);
        if (conn < 0) continue;
        setsockopt(conn, SOL_SOCKET, SO_RCVTIMEO, &timeout_val, sizeof(timeout_val));
        setsockopt(conn, SOL_SOCKET, SO_SNDTIMEO, &timeout_val, sizeof(timeout_val));

        struct timespec start;
        clock_gettime(CLOCK_MONOTONIC, &start);
        int64_t start_ms = (int64_t)start.tv_sec * 1000 + start.tv_nsec / 1000000;
        
        char buffer[DEFAULT_REQ_BUF_CAPACITY]; //реалоком сделать
        ssize_t bytes_read = recv(conn, buffer, sizeof(buffer) - 1, 0);
        if (bytes_read > 0) 
        {
            buffer[bytes_read] = '\0';
            
            char* method = NULL;
            char* url = NULL;
            if (parse_request(buffer, &method, &url) == -1)
            {
                close(conn);
                perror("failed parse_request"); 
                continue;
            }

            cache_key_t cache_key = { .method = method, .url = url };
            cache_entry_t* cache_entry;
            cache_entry = find_in_cache_map(&cache_map, cache_key);
            if (cache_entry == NULL)
            {
                args_t* args = malloc(sizeof(args_t));
                if (!args) 
                {
                    free(method); 
                    free(url); 
                    close(conn); 
                    continue;
                }
                
                args->cache_map = &cache_map;
                args->cache_entry = NULL;
                args->method = method;
                args->url = url;
                args->buffer = strdup(buffer);
                args->conn = conn;
                args->bytes_read = bytes_read;
                args->thread_start_ms = start_ms;
                args->port = port;
                
                pthread_t response_thread_id;
                int rc = pthread_create(&response_thread_id, NULL, send_response, args);
                
                if (rc != 0)
                {
                    perror("pthread_create fail");
                    free(method);
                    free(url);
                    free(args->buffer);
                    close(conn);
                    free(args);
                }
            }
            else
            {
                send_cached_response(conn, cache_entry);
                free_cache_entry(cache_entry);

                printf("есть пробитие: %s %s\n", method, url);
                free(method);
                free(url);

                struct timespec end;
                clock_gettime(CLOCK_MONOTONIC, &end);
                int64_t end_ms = (int64_t)end.tv_sec * 1000 + end.tv_nsec / 1000000;
                printf("send time: %ld\n", end_ms - start_ms);

                shutdown(conn, SHUT_WR);
                close(conn); 
            }
        }
        else close(conn);
    }
    pthread_join(lifetime_thread_id, NULL);
    free_cache_map(&cache_map);
    close(listen_fd);
    return 0;
}