#ifndef WINCE_HTTP_H
#define WINCE_HTTP_H

#include "careasy_client.h"

typedef struct wince_http wince_http;

int wince_http_valid_host(const char *host);
wince_http *wince_http_open(const char *host, unsigned port);
int wince_http_request(void *context, const cm_http_request *request,
                       unsigned char *body, size_t capacity,
                       cm_http_response *response);
const char *wince_http_error(const wince_http *client);
void wince_http_close(wince_http *client);
void wince_http_set_log(wince_http *client, const unsigned short *path);

#endif
