#ifndef CACHE_H
#define CACHE_H

#include <stdio.h>
#include <time.h>
#include <string.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdatomic.h>

#define CACHE_MAP_DEFAULT_SIZE 16
#define CACHE_ENTRY_LIFETIME_MS 10000
#define LIFETIME_CHECK_MS 500

typedef struct 
{
    char* method;
    char* url;
} cache_key_t;

typedef struct 
{
    char* name;
    char* value;
} http_header_t;

typedef struct 
{
    http_header_t* items;
    size_t count;
    size_t capacity;
} http_headers_t;

typedef struct 
{
    cache_key_t key;
    int status;
    size_t size;
    http_headers_t headers;
    char* body;
    int64_t last_used_ms;
} cache_entry_t;

typedef struct 
{
    size_t size;
    size_t capacity;
    cache_entry_t** entries;
    pthread_mutex_t mutex;
} cache_map_t;

typedef struct 
{
    cache_map_t* cache_map;
    atomic_bool* running;
} check_lifetimes_args_t;

int init_cache_map(cache_map_t* cache_map);
int add_to_cache_map(cache_map_t* cache_map, cache_entry_t* cache_entry);
int delete_from_cache_map(cache_map_t* cache_map, cache_key_t key);
cache_entry_t* find_in_cache_map(cache_map_t* cache_map, cache_key_t key);
void* check_lifetimes(void* arg);
void free_cache_entry(cache_entry_t* entry);
int key_equal(cache_key_t key1, cache_key_t key2);
void free_cache_map(cache_map_t* cache_map);

#endif