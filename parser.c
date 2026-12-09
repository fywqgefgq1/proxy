#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "parser.h"

int parse_req_method(char** method, const char* start, const char* end)
{
    size_t method_len = end - start;
    *method = (char*)malloc(method_len + 1);
    if (!*method) return -1;
    memcpy(*method, start, method_len);
    (*method)[method_len] = '\0';
    return 0;
}

int parse_req_url(char** url, const char* start, const char* end)
{
    size_t url_len = end - start;
    *url = (char*)malloc(url_len + 1);
    if (!*url) return -1;
    memcpy(*url, start, url_len);
    (*url)[url_len] = '\0';
    return 0;
}

int parse_request(const char* buffer, char** method, char** url)
{
    if (!buffer) return -1;
    const char* start;
    const char* end;

    start = buffer;
    while (*start && isspace((unsigned char)*start)) start++;
    if (!*start) return -1;

    end = start;
    while (*end && !isspace((unsigned char)*end)) end++;
    if (!*end) return -1;

    if (parse_req_method(method, start, end) == -1) return -1;

    start = end;
    while (*start && isspace((unsigned char)*start)) start++;
    if (!*start) 
    {
        free(*method);
        *method = NULL;
        return -1;
    }

    end = start;
    while (*end && !isspace((unsigned char)*end)) end++;

    if (parse_req_url(url, start, end) == -1)
    {
        free(*method);
        *method = NULL;
    }

    return 0;
}

int parse_url(const char* url, char** host, int* port, char** path) 
{
    if (!url || !host || !port || !path) return -1;
    const char* start = url;
    const char* host_end;
    const char* path_start;

    if (strncmp(start, "http://", 7) != 0) return -1;
    start += 7;
    host_end = strchr(start, '/');
    if (host_end) path_start = host_end;
    else 
    {
        host_end = start + strlen(start);
        path_start = "/";
    }

    const char* colon = strchr(start, ':');
    const char* host_str_end = (colon && colon < host_end) ? colon : host_end;
    size_t host_len = host_str_end - start;
    if (host_len == 0) return -1;

    *host = (char*)malloc(host_len + 1);
    if (!*host) return -1;
    memcpy(*host, start, host_len);
    (*host)[host_len] = '\0';

    if (colon && colon < host_end) 
    {
        *port = atoi(colon + 1);
        if (*port <= 0 || *port > 65535) *port = 80;
    } 
    else *port = 80;

    size_t path_len = strlen(path_start);
    *path = (char*)malloc(path_len + 1);
    if (!*path) 
    {
        free(*host);
        return -1;
    }
    memcpy(*path, path_start, path_len);
    (*path)[path_len] = '\0';

    return 0;
}

int parse_response(const char* buffer, size_t total_len, int* status, http_headers_t* headers, char** body, size_t* body_size)
{
    *body = NULL;
    *body_size = 0;
    headers->items = NULL;
    headers->count = 0;
    headers->capacity = 0;

    const char* header_end = strstr(buffer, "\r\n\r\n");
    if (!header_end) return -1;

    const char* space1 = strchr(buffer, ' ');
    if (!space1) return -1;
    *status = atoi(space1 + 1);

    const char* line_start = strstr(buffer, "\r\n") + 2;
    headers->count = 0;
    headers->capacity = 8;
    headers->items = (http_header_t*)malloc(sizeof(http_header_t) * headers->capacity);
    if (!headers->items) return -1;

    while (line_start < header_end) 
    {
        const char* line_end = strstr(line_start, "\r\n");
        if (!line_end || line_end > header_end) break;

        const char* colon = strchr(line_start, ':');
        if (colon && colon < line_end) 
        {
            size_t name_len = colon - line_start;
            char* name = (char*)malloc(name_len + 1);
            memcpy(name, line_start, name_len);
            name[name_len] = '\0';

            const char* val_start = colon + 1;
            while (val_start < line_end && isspace((unsigned char)*val_start)) val_start++;
            const char* val_end = line_end;
            while (val_end > val_start && isspace((unsigned char)*(val_end - 1))) val_end--;

            size_t val_len = val_end - val_start;
            char* value = (char*)malloc(val_len + 1);
            memcpy(value, val_start, val_len);
            value[val_len] = '\0';

            if (headers->count >= headers->capacity) 
            {
                size_t new_capacity = headers->capacity * 2;
                http_header_t* temp = realloc(headers->items, sizeof(http_header_t) * new_capacity);
                if (!temp)
                {
                    free(name);
                    free(value);
                    return -1; 
                }
                headers->items = temp;
                headers->capacity = new_capacity;
            }
            headers->items[headers->count].name = name;
            headers->items[headers->count].value = value;
            headers->count++;
        }
        line_start = line_end + 2;
    }

    const char* body_start = header_end + 4;
    *body_size = total_len - (body_start - buffer);
    *body = (char*)malloc(*body_size + 1);
    if (!*body) return -1;
    memcpy(*body, body_start, *body_size);
    (*body)[*body_size] = '\0';

    return 0;
}