#include "cache.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int key_equal(cache_key_t key1, cache_key_t key2)
{
    return ((strcmp(key1.method, key2.method) == 0) && (strcmp(key1.url, key2.url) == 0));
}

int init_cache_map(cache_map_t* cache_map)
{
    if (!cache_map) return -1;
    cache_map->size = 0;
    cache_map->capacity = 0;
    cache_map->entries = NULL;
    pthread_mutex_init(&cache_map->mutex, NULL);
    return 0;
}

int add_to_cache_map(cache_map_t* cache_map, cache_entry_t* cache_entry)
{
    pthread_mutex_lock(&cache_map->mutex);
    if (cache_map->size + 1 > cache_map->capacity)
    {
        int new_size = cache_map->capacity ? cache_map->capacity * 2 : CACHE_MAP_DEFAULT_SIZE;
        cache_entry_t** p = (cache_entry_t**)realloc(cache_map->entries, sizeof(cache_entry_t*) * new_size);
        if (!p) 
        {
            pthread_mutex_unlock(&cache_map->mutex);
            return -1;
        }
        cache_map->entries = p;
        cache_map->capacity = new_size;
    }
    cache_map->entries[cache_map->size++] = cache_entry;
    pthread_mutex_unlock(&cache_map->mutex);
    return 0;
}

void* check_lifetimes(void* arg)
{
    check_lifetimes_args_t* args = (check_lifetimes_args_t*)arg;
    cache_map_t* cache_map = args->cache_map;
    atomic_bool* running = args->running;

    while (atomic_load(running))
    {
        pthread_mutex_lock(&cache_map->mutex);
        struct timespec now;
        size_t i = 0;
        while (i < cache_map->size)
        {
            clock_gettime(CLOCK_MONOTONIC, &now);
            int64_t now_ms = (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
            if (now_ms - cache_map->entries[i]->last_used_ms > CACHE_ENTRY_LIFETIME_MS)
            {
                cache_entry_t* expired = cache_map->entries[i];
                memmove(&cache_map->entries[i], &cache_map->entries[i+1], (cache_map->size - i - 1) * sizeof(cache_entry_t*));
                cache_map->size--;
                free_cache_entry(expired);
            }
            else i++;
        }
        pthread_mutex_unlock(&cache_map->mutex);
        usleep(LIFETIME_CHECK_MS * 1000);
    }
    return NULL;
}

int delete_from_cache_map(cache_map_t* cache_map, cache_key_t key)
{
    cache_entry_t* entry_to_delete = NULL;
    pthread_mutex_lock(&cache_map->mutex);
    for (size_t i = 0; i < cache_map->size; i++)
    {
        if (key_equal(cache_map->entries[i]->key, key))
        {
            entry_to_delete = cache_map->entries[i];
            memmove(&cache_map->entries[i], &cache_map->entries[i+1], (cache_map->size - i - 1) * sizeof(*cache_map->entries));
            cache_map->size--;
            break;
        }
    }
    
    if (entry_to_delete) free_cache_entry(entry_to_delete);
    pthread_mutex_unlock(&cache_map->mutex);
    return entry_to_delete ? 0 : -1;
}

void free_cache_entry(cache_entry_t* entry)
{
    if (!entry) return;
    
    free(entry->key.method);
    free(entry->key.url);
    for (size_t i = 0; i < entry->headers.count; i++)
    {
        free(entry->headers.items[i].name);
        free(entry->headers.items[i].value);
    }
    free(entry->headers.items);
    free(entry->body);
    free(entry);
}

cache_entry_t* find_in_cache_map(cache_map_t* cache_map, cache_key_t key)
{
    pthread_mutex_lock(&cache_map->mutex);
    for (int i = 0; i < cache_map->size; i++)
    {
        if (key_equal(cache_map->entries[i]->key, key)) 
        {
            cache_entry_t* found_entry = cache_map->entries[i];

            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            found_entry->last_used_ms = (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;

            cache_entry_t* copy = malloc(sizeof(cache_entry_t));
            if (!copy) 
            {
                perror("cache_entry copy malloc fail");
                pthread_mutex_unlock(&cache_map->mutex);
                return NULL;
            }

            copy->key.method = strdup(found_entry->key.method);
            copy->key.url = strdup(found_entry->key.url);
            copy->headers.capacity = found_entry->headers.count;
            copy->headers.count = found_entry->headers.count;
            copy->headers.items = malloc(sizeof(http_header_t) * copy->headers.capacity);
            for (size_t j = 0; j < found_entry->headers.count; j++) 
            {
                copy->headers.items[j].name = strdup(found_entry->headers.items[j].name);
                copy->headers.items[j].value = strdup(found_entry->headers.items[j].value);
            }

            copy->size = found_entry->size;
            copy->body = malloc(found_entry->size + 1);
            memcpy(copy->body, found_entry->body, found_entry->size);
            copy->body[found_entry->size] = '\0';
            copy->status = found_entry->status;
            copy->last_used_ms = found_entry->last_used_ms;
            
            pthread_mutex_unlock(&cache_map->mutex);
            return copy;
        }
    }
    pthread_mutex_unlock(&cache_map->mutex);
    return NULL;
}

void free_cache_map(cache_map_t* cache_map)
{
    if (!cache_map) return;
    for (size_t i = 0; i < cache_map->size; i++) 
    {
        free_cache_entry(cache_map->entries[i]);
    }
    free(cache_map->entries);
    cache_map->entries = NULL;
    cache_map->size = 0;
    cache_map->capacity = 0;

    pthread_mutex_destroy(&cache_map->mutex);
}