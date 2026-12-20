#ifndef CARMODE_ADDRESS_H
#define CARMODE_ADDRESS_H

#define CM_ADDRESS_INPUT_CAPACITY 64

typedef struct {
    char host[16];
    char text[32];
    unsigned port;
} cm_address;

int cm_address_parse(const char *input, cm_address *output);

#endif
