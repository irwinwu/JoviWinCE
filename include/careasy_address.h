#ifndef CAREASY_ADDRESS_H
#define CAREASY_ADDRESS_H

#define CM_ADDRESS_INPUT_CAPACITY 64
#define CAREASY_DEFAULT_PORT 5678

typedef struct {
    char host[16];
    char text[32];
    unsigned port;
} cm_address;

int cm_address_parse(const char *input, cm_address *output);

#endif
