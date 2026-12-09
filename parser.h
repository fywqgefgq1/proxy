#ifndef PARSER_H
#define PARSER_H

#include "cache.h"

int parse_req_method(char** method, const char* start, const char* end);
int parse_req_url(char** url, const char* start, const char* end);
int parse_request(const char* buffer, char** method, char** url);
int parse_url(const char* url, char** host, int* port, char** path);
int parse_response(const char* buffer, size_t total_len, int* status, http_headers_t* headers, char** body, size_t* body_size);

#endif